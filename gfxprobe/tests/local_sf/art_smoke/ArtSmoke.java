package io.androidcontainer.tests;

import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.HashSet;
import java.util.Set;

/** Small runtime check, deliberately independent of Binder and SystemServer. */
public final class ArtSmoke {
    private static long calculate(int count) {
        long sum = 17;
        for (int i = 0; i < count; ++i) sum = (sum * 31 + i) ^ (sum >>> 11);
        return sum;
    }

    public static void main(String[] args) throws Exception {
        long start = System.nanoTime();
        long[] result = new long[2];
        Thread a = new Thread(() -> result[0] = calculate(12000));
        Thread b = new Thread(() -> result[1] = calculate(12000));
        a.start(); b.start(); a.join(); b.join();
        if (result[0] != 4073444695816706738L || result[0] != result[1])
            throw new AssertionError("worker result mismatch");
        for (int i = 0; i < 100; ++i) {
            try { throw new IllegalArgumentException("exception"); }
            catch (IllegalArgumentException expected) {
                if (!"exception".equals(expected.getMessage())) throw expected;
            }
        }
        long reflected = (Long) ArtSmoke.class.getDeclaredMethod("calculate", int.class).invoke(null, 12000);
        if (reflected != result[0]) throw new AssertionError("reflection mismatch");
        // Mapping names establish that ART actually accepted the image; an
        // exit status alone can hide AndroidRuntime initialization failure.
        Set<String> images = new HashSet<>();
        for (String line : Files.readAllLines(Paths.get("/proc/self/maps"))) {
            int path = line.indexOf("/system/framework/arm64/boot");
            if (path >= 0 && line.endsWith(".art")) images.add(line.substring(path));
        }
        String report = "ART_SMOKE images=" + images.size() + " checksum=" + reflected
                + " workMs=" + ((System.nanoTime() - start) / 1000000);
        Files.write(Paths.get("/data/art-smoke-result"), report.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        System.out.println(report);
    }
}
