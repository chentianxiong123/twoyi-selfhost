package io.androidcontainer.localsf;

import java.nio.file.*;
import java.nio.file.attribute.BasicFileAttributes;

/** Host JVM checks for the destructive part of session preparation. */
public final class GuestFilesTest {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    private static void write(Path root, String name, String value) throws Exception {
        Path file = root.resolve(name);
        Files.createDirectories(file.getParent());
        Files.writeString(file, value);
    }

    public static void main(String[] args) throws Exception {
        Path scratch = Files.createTempDirectory("guest-files-");
        try {
            Path root = scratch.resolve("b"), outside = scratch.resolve("outside");
            write(outside, "keep", "untouched");
            write(root, "data/user/0/app/prefs.xml", "user setting");
            write(root, "data/system/packages.xml", "package state");
            write(root, "storage/emulated/0/Pictures/user.png", "user image");
            write(root, "system/runtime", "old runtime");
            write(root, "data/bootstrap.jar", "old bootstrap");
            write(root, "data/app-hwui", "old choice");
            write(root, "data/native-dns", "old resolver choice");
            write(root, "data/native-binder", "old Binder choice");
            write(root, "data/launch-package", "old target");
            write(root, "data/launch-url", "https://old.example/");
            Files.createSymbolicLink(root.resolve("data/import"), outside);
            Files.createSymbolicLink(root.resolve("runtime-link"), outside);
            GuestFiles.refresh(root, true, false);
            GuestFiles.pruneImports(root, java.util.Collections.emptySet());
            check(Files.readString(root.resolve("data/user/0/app/prefs.xml")).equals("user setting"), "lost app data");
            check(Files.readString(root.resolve("data/system/packages.xml")).equals("package state"), "lost PMS state");
            check(Files.exists(root.resolve("storage/emulated/0/Pictures/user.png")), "lost shared storage");
            check(Files.exists(root.resolve("system/runtime")) && Files.exists(root.resolve("data/bootstrap.jar")),
                    "runtime removed before archive comparison");
            for (String name : new String[]{"data/app-hwui", "data/native-dns", "data/native-binder", "data/launch-package",
                    "data/launch-url", "data/import", "runtime-link"})
                check(!Files.exists(root.resolve(name), LinkOption.NOFOLLOW_LINKS), "stale input: " + name);
            check(Files.readString(outside.resolve("keep")).equals("untouched"), "followed deletion symlink");
            check(Files.readSymbolicLink(root.resolve("sdcard")).equals(Paths.get("storage/emulated/0")), "bad sdcard");
            GuestFiles.refresh(root, true, false);
            check(Files.exists(root.resolve("data/user/0/app/prefs.xml")) &&
                    Files.exists(root.resolve("sdcard/Pictures/user.png")), "second cold start lost state");
            check(GuestFiles.seed("data/system/users/0/settings_config.xml") &&
                    GuestFiles.seed("storage/emulated/0/Pictures/user.png") &&
                    !GuestFiles.seed("data/bootstrap.jar") &&
                    !GuestFiles.seed("system/framework/framework.jar"), "archive refresh policy");
            Path test = scratch.resolve("b-test");
            write(test, "data/user/old", "test state");
            GuestFiles.refresh(test, true, true);
            check(!Files.exists(test.resolve("data/user/old")), "test data not reset");
            check(Files.exists(root.resolve("data/user/0/app/prefs.xml")), "test reset erased real data");
            Path legacy = scratch.resolve("r");
            write(legacy, "data/user/0/profile/app/state", "legacy data");
            write(legacy, "data/runtime", "stale");
            GuestFiles.refresh(legacy, false, false);
            check(Files.exists(legacy.resolve("data/user/0/profile/app/state")) &&
                    !Files.exists(legacy.resolve("data/runtime")), "legacy retention changed");
            System.out.println("GuestFiles: data/PMS/storage retained, runtime kept for comparison, tests isolated, symlinks not followed");
        } finally {
            Files.walkFileTree(scratch, new SimpleFileVisitor<Path>() {
                @Override public FileVisitResult visitFile(Path path, BasicFileAttributes attrs) throws java.io.IOException {
                    Files.delete(path); return FileVisitResult.CONTINUE;
                }
                @Override public FileVisitResult postVisitDirectory(Path path, java.io.IOException error) throws java.io.IOException {
                    if (error != null) throw error;
                    Files.delete(path); return FileVisitResult.CONTINUE;
                }
            });
        }
    }
}
