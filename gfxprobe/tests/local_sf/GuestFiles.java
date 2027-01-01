package io.androidcontainer.localsf;

import java.io.*;
import java.nio.file.*;
import java.nio.file.attribute.BasicFileAttributes;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.*;
import java.util.zip.*;

/** Refresh runtime files without traversing retained guest data or symlinks. */
final class GuestFiles {
    private static final String INDEX = ".runtime-index";
    private static final Set<String> RUNTIME = new HashSet<>(Arrays.asList(
            "system", "system_ext", "vendor", "product", "apex", "linkerconfig"));
    private static final Set<String> PAYLOAD = new HashSet<>(Arrays.asList(
            "data/bootstrap.jar", "data/container-zygote", "data/bootclasspath",
            "data/serverclasspath", "data/standalone", "data/sf-scene",
            "data/sketch.apk", "data/ready"));

    static boolean seed(String name) {
        return name.startsWith("storage/") || (name.startsWith("data/") && !PAYLOAD.contains(name));
    }

    static void refresh(Path root, boolean system, boolean isolated) throws IOException {
        if (Files.isSymbolicLink(root)) throw new IOException("symlink root: " + root);
        Set<Path> retained = new HashSet<>();
        if (system) {
            for (String name : RUNTIME) retained.add(root.resolve(name));
            for (String name : PAYLOAD) retained.add(root.resolve(name));
            retained.add(root.resolve(INDEX));
        }
        if (!isolated) {
            retained.add(root.resolve(system ? "data" : "data/user"));
            if (system) retained.add(root.resolve("storage"));
        }
        remove(root, retained);
        Files.createDirectories(root);
        if (system) {
            // Keep immutable payloads and imports; only per-session inputs reset.
            for (String name : new String[]{"data/app-hwui", "data/desktop-mode", "data/native-dns", "data/native-binder",
                    "data/launch-package", "data/launch-url", "data/boot-failure.log", "data/host-network", "data/host-network.new"})
                remove(root.resolve(name), Collections.emptySet());
            Files.createDirectories(root.resolve("storage/emulated/0"));
            Files.createSymbolicLink(root.resolve("sdcard"), Paths.get("storage/emulated/0"));
        }
    }

    static final class Result {
        int reused, written, removed;
        long bytes;
        @Override public String toString() {
            return "runtime reused=" + reused + " written=" + written + " removed=" + removed + " bytes=" + bytes;
        }
    }

    private static String name(String value) throws IOException {
        String[] parts = value.split("/", -1);
        if (parts.length < 2 || !(RUNTIME.contains(parts[0]) || parts[0].equals("data") ||
                parts[0].equals("storage") || value.equals("dev/__properties__")))
            throw new IOException("unsupported runtime entry: " + value);
        for (String part : parts) if (part.isEmpty() || part.equals(".") || part.equals("..") ||
                part.indexOf('\\') >= 0 || part.indexOf('\t') >= 0 || part.indexOf('\n') >= 0 || part.indexOf('\r') >= 0)
            throw new IOException("bad runtime entry: " + value);
        return value;
    }

    private static String signature(ZipEntry entry, Path file) throws IOException {
        BasicFileAttributes attrs = Files.readAttributes(file, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
        if (!attrs.isRegularFile() || attrs.size() != entry.getSize()) return null;
        return entry.getSize() + " " + entry.getCrc() + " " + attrs.lastModifiedTime();
    }

    private static Map<String, String> readIndex(Path file) throws IOException {
        Map<String, String> result = new TreeMap<>();
        if (!Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS)) return result;
        try (BufferedReader in = Files.newBufferedReader(file)) {
            if (!"runtime-v1".equals(in.readLine())) return result;
            for (String line; (line = in.readLine()) != null;) {
                int tab = line.indexOf('\t');
                if (tab < 0 || line.length() > 4096 || result.size() >= 10000) return new TreeMap<>();
                String key = name(line.substring(0, tab));
                if (seed(key) || result.put(key, line.substring(tab + 1)) != null) return new TreeMap<>();
            }
        } catch (IllegalArgumentException | IOException invalid) {
            // A missing/partial index causes read-only content comparison, never a data reset.
            return new TreeMap<>();
        }
        return result;
    }

    private static void parents(Path root, Path file) throws IOException {
        Path cursor = root;
        for (Path part : root.relativize(file.getParent())) {
            cursor = cursor.resolve(part);
            if (!Files.exists(cursor, LinkOption.NOFOLLOW_LINKS)) Files.createDirectory(cursor);
            if (!Files.isDirectory(cursor, LinkOption.NOFOLLOW_LINKS))
                throw new IOException("non-directory runtime parent: " + cursor);
        }
    }

    private static long crc(Path path) throws IOException {
        CRC32 crc = new CRC32();
        try (InputStream in = Files.newInputStream(path)) {
            byte[] block = new byte[65536];
            for (int n; (n = in.read(block)) != -1;) crc.update(block, 0, n);
        }
        return crc.getValue();
    }

    /** Stat-only reuse after a successful copy; CRC verifies adoption and changed content.
     * The index is an I/O cache inside the same app UID, not an integrity/security boundary. */
    static Result stage(Path root, Path archive) throws IOException {
        if (!Files.isDirectory(root, LinkOption.NOFOLLOW_LINKS)) throw new IOException("invalid runtime root: " + root);
        Result result = new Result();
        Map<String, String> previous = readIndex(root.resolve(INDEX)), next = new TreeMap<>();
        try (ZipFile zip = new ZipFile(archive.toFile())) {
            Map<String, ZipEntry> entries = new LinkedHashMap<>();
            Set<Path> keep = new HashSet<>();
            for (Enumeration<? extends ZipEntry> it = zip.entries(); it.hasMoreElements();) {
                ZipEntry entry = it.nextElement();
                if (entry.isDirectory()) continue;
                String key = name(entry.getName());
                if (entry.getSize() < 0 || entry.getCrc() < 0 || entries.put(key, entry) != null)
                    throw new IOException("invalid/duplicate runtime entry: " + key);
                if (!seed(key)) keep.add(root.resolve(key));
            }
            if (entries.isEmpty()) throw new IOException("empty runtime archive");
            for (String key : entries.keySet()) {
                for (Path parent = Paths.get(key).getParent(); parent != null; parent = parent.getParent())
                    if (entries.containsKey(parent.toString())) throw new IOException("runtime file/directory conflict: " + key);
            }
            // Do not leave removed libraries behind, including after an interrupted update.
            // Only immutable runtime trees are pruned; guest data/storage are never scanned.
            for (String dir : RUNTIME) result.removed += remove(root.resolve(dir), keep, false);
            for (String key : PAYLOAD) if (!entries.containsKey(key))
                result.removed += remove(root.resolve(key), Collections.emptySet());
            for (Map.Entry<String, ZipEntry> item : entries.entrySet()) {
                String key = item.getKey();
                ZipEntry entry = item.getValue();
                Path file = root.resolve(key);
                // Existing seeds belong to the user, not to the runtime updater.
                if (seed(key) && Files.exists(file, LinkOption.NOFOLLOW_LINKS)) continue;
                parents(root, file);
                String current = Files.exists(file, LinkOption.NOFOLLOW_LINKS) ? signature(entry, file) : null;
                boolean unchanged = current != null && (current.equals(previous.get(key)) || crc(file) == entry.getCrc());
                if (unchanged) {
                    ++result.reused;
                } else {
                    Path temp = Files.createTempFile(root, ".runtime-", ".tmp");
                    try {
                        CRC32 check = new CRC32();
                        long size = 0;
                        try (InputStream in = zip.getInputStream(entry); OutputStream out = Files.newOutputStream(temp)) {
                            byte[] block = new byte[65536];
                            for (int n; (n = in.read(block)) != -1;) {
                                size += n; check.update(block, 0, n); out.write(block, 0, n);
                            }
                        }
                        if (size != entry.getSize() || check.getValue() != entry.getCrc())
                            throw new IOException("corrupt runtime entry: " + key);
                        if (!temp.toFile().setReadOnly()) throw new IOException("chmod " + temp);
                        // Never truncate a working file; failures leave it intact for the next attempt.
                        Files.move(temp, file, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
                        ++result.written; result.bytes += size;
                    } finally { Files.deleteIfExists(temp); }
                }
                if (!seed(key) && !key.startsWith("dev/")) next.put(key, signature(entry, file));
            }
        }
        if (!next.equals(previous)) {
            Path temp = Files.createTempFile(root, ".runtime-", ".tmp");
            try {
                try (BufferedWriter out = Files.newBufferedWriter(temp)) {
                    out.write("runtime-v1\n");
                    for (Map.Entry<String, String> row : next.entrySet()) {
                        out.write(row.getKey() + "\t" + row.getValue()); out.newLine();
                    }
                }
                Files.move(temp, root.resolve(INDEX), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } finally { Files.deleteIfExists(temp); }
        }
        return result;
    }

    static boolean copyImport(Path root, Path source, String packageName) throws IOException {
        if (!packageName.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+"))
            throw new IOException("invalid import package: " + packageName);
        Path file = root.resolve("data/import/" + packageName + ".apk");
        parents(root, file);
        if (Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS) &&
                Files.size(source) == Files.size(file) && Arrays.equals(digest(source), digest(file))) return false;
        Path temp = Files.createTempFile(root, ".runtime-", ".tmp");
        try {
            Files.copy(source, temp, StandardCopyOption.REPLACE_EXISTING);
            if (!temp.toFile().setReadOnly()) throw new IOException("chmod " + temp);
            Files.move(temp, file, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } finally { Files.deleteIfExists(temp); }
        return true;
    }

    private static byte[] digest(Path file) throws IOException {
        try {
            MessageDigest hash = MessageDigest.getInstance("SHA-256");
            try (InputStream in = Files.newInputStream(file)) {
                byte[] block = new byte[65536];
                for (int n; (n = in.read(block)) != -1;) hash.update(block, 0, n);
            }
            return hash.digest();
        } catch (NoSuchAlgorithmException e) { throw new IOException(e); }
    }

    static void pruneImports(Path root, Set<Path> keep) throws IOException {
        remove(root.resolve("data/import"), keep, false);
    }

    private static int remove(Path root, Set<Path> retained) throws IOException {
        return remove(root, retained, true);
    }

    private static int remove(Path root, Set<Path> retained, boolean retainDirectories) throws IOException {
        if (!Files.exists(root, LinkOption.NOFOLLOW_LINKS)) return 0;
        int[] removed = {0};
        Files.walkFileTree(root, new SimpleFileVisitor<Path>() {
            @Override public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) {
                return retainDirectories && retained.contains(dir) ? FileVisitResult.SKIP_SUBTREE : FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                if (!retained.contains(file) || attrs.isSymbolicLink()) { Files.delete(file); ++removed[0]; }
                return FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult postVisitDirectory(Path dir, IOException error) throws IOException {
                if (error != null) throw error;
                if (retained.stream().noneMatch(path -> path.startsWith(dir) &&
                        (retainDirectories || !path.equals(dir)))) Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
        return removed[0];
    }
}
