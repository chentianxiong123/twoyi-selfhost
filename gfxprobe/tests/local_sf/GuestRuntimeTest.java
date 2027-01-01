package io.androidcontainer.localsf;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.nio.file.attribute.*;
import java.util.*;
import java.util.zip.*;

/** Local filesystem regression: zero immutable writes, real updates and interrupted-copy recovery. */
public final class GuestRuntimeTest {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    private static void write(Path root, String name, String value) throws IOException {
        Path file = root.resolve(name);
        Files.createDirectories(file.getParent());
        Files.deleteIfExists(file);
        Files.write(file, value.getBytes(StandardCharsets.UTF_8));
    }

    private static Path archive(Path scratch, String... pairs) throws IOException {
        Path path = scratch.resolve("system.zip");
        try (ZipOutputStream out = new ZipOutputStream(Files.newOutputStream(path))) {
            for (int i = 0; i < pairs.length; i += 2) {
                byte[] bytes = pairs[i + 1].getBytes(StandardCharsets.UTF_8);
                CRC32 crc = new CRC32(); crc.update(bytes);
                ZipEntry entry = new ZipEntry(pairs[i]);
                entry.setMethod(ZipEntry.STORED); entry.setSize(bytes.length); entry.setCrc(crc.getValue());
                out.putNextEntry(entry); out.write(bytes); out.closeEntry();
            }
        }
        return path;
    }

    private static Object identity(Path path) throws IOException {
        BasicFileAttributes a = Files.readAttributes(path, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
        return Arrays.asList(a.fileKey(), a.lastModifiedTime(), a.size());
    }

    private static void rejects(IoAction action, String message) throws Exception {
        try { action.run(); } catch (IOException expected) { return; }
        throw new AssertionError(message);
    }
    private interface IoAction { void run() throws Exception; }

    public static void main(String[] args) throws Exception {
        Path scratch = Files.createTempDirectory("guest-runtime-");
        try {
            Path root = scratch.resolve("b"), outside = scratch.resolve("outside");
            write(root, "system/lib/unchanged", "same library"); // Migrate an existing installation without rewriting it.
            write(root, "system/lib/obsolete", "obsolete");
            write(root, "data/user/0/app/prefs", "user choice");
            write(root, "data/system/packages.xml", "installed applications");
            write(root, "storage/emulated/0/photo", "photo");
            write(outside, "untouched", "outside");
            Object original = identity(root.resolve("system/lib/unchanged"));
            Path zip = archive(scratch, "system/lib/unchanged", "same library", "system/lib/changed", "before",
                    "data/bootstrap.jar", "bootstrap", "data/system/seed", "initial", "dev/__properties__", "properties");
            GuestFiles.refresh(root, true, false);
            GuestFiles.Result first = GuestFiles.stage(root, zip);
            check(first.reused == 1 && first.written == 4 && first.removed == 1, "bad migration counters: " + first);
            check(original.equals(identity(root.resolve("system/lib/unchanged"))), "migration rewrote matching file");
            write(root, "data/system/seed", "user edited");
            Object library = identity(root.resolve("system/lib/changed")), bootstrap = identity(root.resolve("data/bootstrap.jar"));
            Object index = identity(root.resolve(".runtime-index"));
            GuestFiles.refresh(root, true, false);
            GuestFiles.Result second = GuestFiles.stage(root, zip);
            check(second.written == 1 && second.bytes == 10 && second.reused == 3,
                    "repeat boot wrote more than ephemeral properties: " + second);
            check(library.equals(identity(root.resolve("system/lib/changed"))) &&
                    bootstrap.equals(identity(root.resolve("data/bootstrap.jar"))) &&
                    index.equals(identity(root.resolve(".runtime-index"))), "unchanged file or index rewritten");
            check(Files.readString(root.resolve("data/system/seed")).equals("user edited"), "seed overwritten");

            zip = archive(scratch, "system/lib/unchanged", "same library", "system/lib/changed", "after!",
                    "data/bootstrap.jar", "bootstrap", "data/system/seed", "new default", "dev/__properties__", "properties");
            GuestFiles.Result upgrade = GuestFiles.stage(root, zip);
            check(upgrade.written == 1 && upgrade.bytes == 6, "update rewrote unrelated files: " + upgrade);
            check(original.equals(identity(root.resolve("system/lib/unchanged"))), "update rewrote unchanged library");
            check(Files.readString(root.resolve("data/system/seed")).equals("user edited"), "update overwrote seed");

            // Broken entries must not truncate their previous working version or commit the new index.
            Object beforeFailure = identity(root.resolve(".runtime-index"));
            zip = archive(scratch, "system/lib/unchanged", "same library", "system/lib/changed", "corrupt-payload",
                    "data/bootstrap.jar", "bootstrap", "data/system/seed", "initial", "dev/__properties__", "properties");
            byte[] corrupt = Files.readAllBytes(zip);
            int offset = new String(corrupt, StandardCharsets.ISO_8859_1).indexOf("corrupt-payload");
            check(offset >= 0, "bad corruption fixture"); corrupt[offset] ^= 1; Files.write(zip, corrupt);
            final Path damagedZip = zip;
            rejects(() -> GuestFiles.stage(root, damagedZip), "corrupt ZIP accepted");
            check(Files.readString(root.resolve("system/lib/changed")).equals("after!"), "corrupt update truncated working file");
            check(beforeFailure.equals(identity(root.resolve(".runtime-index"))), "failed update committed index");

            zip = archive(scratch, "system/lib/unchanged", "same library", "data/bootstrap.jar", "bootstrap",
                    "data/system/seed", "initial", "dev/__properties__", "properties");
            GuestFiles.Result removed = GuestFiles.stage(root, zip);
            check(removed.written == 0 && !Files.exists(root.resolve("system/lib/changed")), "removed library retained");
            Files.delete(root.resolve(".runtime-index"));
            check(GuestFiles.stage(root, zip).written == 0, "index loss forced full rewrite");
            write(root, ".runtime-index", "runtime-v1\ndata/user/0/app/prefs\tmalicious\n");
            check(GuestFiles.stage(root, zip).written == 0, "invalid index forced rewrite");
            write(root, "system/lib/unchanged", "evil library"); // Same length, different content; force distinct mtime.
            Files.setLastModifiedTime(root.resolve("system/lib/unchanged"), FileTime.fromMillis(1));
            check(GuestFiles.stage(root, zip).written == 1, "changed deployed file not repaired");
            Files.delete(root.resolve("system/lib/unchanged"));
            Files.createSymbolicLink(root.resolve("system/lib/unchanged"), outside.resolve("untouched"));
            GuestFiles.stage(root, zip);
            check(!Files.isSymbolicLink(root.resolve("system/lib/unchanged")) &&
                    Files.readString(outside.resolve("untouched")).equals("outside"), "followed runtime symlink");
            Files.delete(root.resolve("system/lib/unchanged")); Files.delete(root.resolve("system/lib"));
            Files.createSymbolicLink(root.resolve("system/lib"), outside);
            GuestFiles.stage(root, zip);
            check(!Files.isSymbolicLink(root.resolve("system/lib")) && !Files.exists(outside.resolve("unchanged")),
                    "followed runtime parent symlink");

            Path valid = scratch.resolve("valid.zip"); Files.copy(zip, valid);
            Path traversal = archive(scratch, "system/../../outside/untouched", "bad");
            rejects(() -> GuestFiles.stage(root, traversal), "path traversal accepted");
            Path conflict = archive(scratch, "system/file", "file", "system/file/child", "child");
            rejects(() -> GuestFiles.stage(root, conflict), "file/parent conflict accepted");
            check(Files.readString(root.resolve("data/user/0/app/prefs")).equals("user choice") &&
                    Files.readString(root.resolve("data/system/packages.xml")).equals("installed applications") &&
                    Files.readString(root.resolve("storage/emulated/0/photo")).equals("photo"), "lost normal-session data");

            // Isolated tests reset mutable state without recopying their immutable runtime.
            Path test = scratch.resolve("b-test");
            GuestFiles.refresh(test, true, true); GuestFiles.stage(test, valid);
            Object testLibrary = identity(test.resolve("system/lib/unchanged"));
            write(test, "data/user/0/app/prefs", "test-only"); write(test, "data/guest.log", "stale log");
            write(test, "storage/emulated/0/photo", "test-only");
            GuestFiles.refresh(test, true, true);
            GuestFiles.Result isolated = GuestFiles.stage(test, valid);
            check(isolated.written == 2 && !Files.exists(test.resolve("data/user/0/app/prefs")) &&
                    !Files.exists(test.resolve("data/guest.log")) && !Files.exists(test.resolve("storage/emulated/0/photo")),
                    "test state retained or runtime recopied: " + isolated);
            check(testLibrary.equals(identity(test.resolve("system/lib/unchanged"))), "test runtime recopied");
            check(Files.exists(root.resolve("data/user/0/app/prefs")), "test reset touched normal session");

            Path source = scratch.resolve("app.apk"); Files.writeString(source, "signed-apk-placeholder");
            check(GuestFiles.copyImport(root, source, "example.app"), "first import skipped");
            Object imported = identity(root.resolve("data/import/example.app.apk"));
            GuestFiles.refresh(root, true, false);
            Set<Path> keep = Collections.singleton(root.resolve("data/import/example.app.apk"));
            GuestFiles.pruneImports(root, keep);
            check(!GuestFiles.copyImport(root, source, "example.app") &&
                    imported.equals(identity(root.resolve("data/import/example.app.apk"))), "unchanged import rewritten");
            Files.writeString(source, "updated-apk-placeholder");
            check(GuestFiles.copyImport(root, source, "example.app"), "changed import not copied");
            GuestFiles.pruneImports(root, Collections.emptySet());
            check(!Files.exists(root.resolve("data/import/example.app.apk")), "stale import retained");
            Files.createSymbolicLink(root.resolve("data/import"), outside);
            rejects(() -> GuestFiles.copyImport(root, source, "example.app"), "followed import directory symlink");
            check(!Files.exists(outside.resolve("example.app.apk")), "wrote outside import root");
            System.out.println("GuestRuntime: migration/repeat/update/removal/corrupt ZIP/recovery/path safety/test reset/import reuse passed");
            if (args.length == 1) {
                Path real = scratch.resolve("real-archive");
                long properties, seeds; int seedCount;
                try (ZipFile input = new ZipFile(args[0])) {
                    properties = input.getEntry("dev/__properties__").getSize();
                    seeds = input.stream().filter(e -> GuestFiles.seed(e.getName())).mapToLong(ZipEntry::getSize).sum();
                    seedCount = (int)input.stream().filter(e -> GuestFiles.seed(e.getName())).count();
                }
                GuestFiles.refresh(real, true, true);
                GuestFiles.Result initial = GuestFiles.stage(real, Paths.get(args[0]));
                GuestFiles.refresh(real, true, true);
                GuestFiles.Result repeat = GuestFiles.stage(real, Paths.get(args[0]));
                check(repeat.written == seedCount + 1 && repeat.bytes == properties + seeds &&
                        repeat.reused == initial.written - repeat.written,
                        "real isolated archive recopied runtime: " + repeat);
                GuestFiles.refresh(real, true, false);
                GuestFiles.Result normal = GuestFiles.stage(real, Paths.get(args[0]));
                check(normal.written == 1 && normal.bytes == properties && normal.reused == repeat.reused,
                        "real normal archive recopied runtime: " + normal);
                System.out.println("Real archive initial: " + initial);
                System.out.println("Real archive isolated repeat: " + repeat);
                System.out.println("Real archive normal repeat: " + normal);
            }
        } finally {
            Files.walkFileTree(scratch, new SimpleFileVisitor<Path>() {
                @Override public FileVisitResult visitFile(Path path, BasicFileAttributes attrs) throws IOException {
                    Files.delete(path); return FileVisitResult.CONTINUE;
                }
                @Override public FileVisitResult postVisitDirectory(Path path, IOException error) throws IOException {
                    if (error != null) throw error;
                    Files.delete(path); return FileVisitResult.CONTINUE;
                }
            });
        }
    }
}
