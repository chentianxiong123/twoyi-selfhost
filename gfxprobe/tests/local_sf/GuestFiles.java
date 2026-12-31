package io.androidcontainer.localsf;

import java.io.IOException;
import java.nio.file.*;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

/** Refresh runtime files without traversing retained guest data or symlinks. */
final class GuestFiles {
    private static final Set<String> PAYLOAD = new HashSet<>(Arrays.asList(
            "data/bootstrap.jar", "data/container-zygote", "data/bootclasspath",
            "data/serverclasspath", "data/standalone", "data/sf-scene",
            "data/sketch.apk", "data/ready"));

    static boolean seed(String name) {
        return name.startsWith("storage/") || (name.startsWith("data/") && !PAYLOAD.contains(name));
    }

    static void refresh(Path root, boolean system, boolean isolated) throws IOException {
        Set<Path> retained = new HashSet<>();
        if (!isolated) {
            retained.add(root.resolve(system ? "data" : "data/user"));
            if (system) retained.add(root.resolve("storage"));
        }
        remove(root, retained);
        Files.createDirectories(root);
        if (system) {
            // These are session inputs, never installed application state.
            for (String name : PAYLOAD) remove(root.resolve(name), java.util.Collections.emptySet());
            for (String name : new String[]{"data/import", "data/app-hwui", "data/desktop-mode", "data/native-dns", "data/native-binder",
                    "data/launch-package", "data/launch-url", "data/boot-failure.log", "data/host-network", "data/host-network.new"})
                remove(root.resolve(name), java.util.Collections.emptySet());
            Files.createDirectories(root.resolve("storage/emulated/0"));
            Files.createSymbolicLink(root.resolve("sdcard"), Paths.get("storage/emulated/0"));
        }
    }

    private static void remove(Path root, Set<Path> retained) throws IOException {
        if (!Files.exists(root, LinkOption.NOFOLLOW_LINKS)) return;
        Files.walkFileTree(root, new SimpleFileVisitor<Path>() {
            @Override public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) {
                return retained.contains(dir) ? FileVisitResult.SKIP_SUBTREE : FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                Files.delete(file);
                return FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult postVisitDirectory(Path dir, IOException error) throws IOException {
                if (error != null) throw error;
                if (retained.stream().noneMatch(path -> path.startsWith(dir))) Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
    }
}
