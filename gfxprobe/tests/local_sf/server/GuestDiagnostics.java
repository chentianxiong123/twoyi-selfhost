package io.androidcontainer.server;

import android.os.Process;
import java.io.PrintWriter;
import java.util.Map;

/** Preserve the original guest exception before RuntimeInit abbreviates it. */
final class GuestDiagnostics {
    static void install() {
        Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        if (previous == null) throw new IllegalStateException("RuntimeInit crash handler unavailable");
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            try {
                System.err.println("GuestCrash: pid=" + Process.myPid() + " thread=" + thread.getName());
                error.printStackTrace(System.err);
                snapshot("/data/anr/guest-crash-" + Process.myPid() + ".log", error);
            } finally {
                // Keep Android's reporting, process termination and death notification.
                previous.uncaughtException(thread, error);
            }
        });
    }

    static void snapshot(String path, Throwable error) {
        try (PrintWriter out = new PrintWriter(path)) {
            out.println("GuestDiagnostics: pid=" + Process.myPid() + " thread=" +
                    Thread.currentThread().getName());
            error.printStackTrace(out);
            for (Map.Entry<Thread, StackTraceElement[]> entry : Thread.getAllStackTraces().entrySet()) {
                Thread thread = entry.getKey();
                out.println("\nThread \"" + thread.getName() + "\" state=" + thread.getState());
                for (StackTraceElement frame : entry.getValue()) out.println("    at " + frame);
            }
        } catch (Throwable failed) {
            System.err.println("GuestDiagnostics: snapshot failed: " + failed);
        }
    }
}
