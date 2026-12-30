package io.androidcontainer.input;

/** Bounded, pointer-free UTF-16 messages on the session's inherited input FD. */
public final class ImeProtocol {
    private ImeProtocol() {}
    public static final String SERVICE = "container_input", TOKEN = "io.androidcontainer.input.v1";
    public static final String PACKAGE = "io.androidcontainer.ime", COMPONENT = PACKAGE + "/.BridgeIme";
    public static final int MAGIC = 0x4143494d, HEADER = 16, MAX_TEXT = 4096;
    public static final int REGISTER = 1, REPORT = 2, COMMAND = 1;
    public static final int STATE = 100, COMMIT = 101, COMPOSE = 102, FINISH = 103,
            DELETE = 104, DELETE_POINTS = 105, SELECT = 106, REGION = 107,
            ACTION = 108, KEY = 109, BEGIN = 110, END = 111, HIDE = 112;
    public static final int ACTIVE = 1, SHOW = 2, PASSWORD = 4, SNAPSHOT = 8;
    // 0 magic, 1 operation, 2 focus epoch, 3 command/ack serial. Commands: 4..7 args.
    // State: 4 inputType, 5 imeOptions, 6..7 selection, 8..9 composing,
    // 10 flags, 11 text offset; 12 text length; 13..15 reserved.
    public static int[] packet(int operation, int epoch, int serial, int a, int b, CharSequence text) {
        int n = text == null ? 0 : text.length();
        if (n > MAX_TEXT) throw new IllegalArgumentException("IME text exceeds session limit");
        int[] p = new int[HEADER + n];
        p[0] = MAGIC; p[1] = operation; p[2] = epoch; p[3] = serial; p[4] = a; p[5] = b; p[12] = n;
        for (int i = 0; i < n; ++i) p[HEADER + i] = text.charAt(i);
        return p;
    }
    public static boolean valid(int[] p, boolean state) {
        if (p == null || p.length < HEADER || p.length > HEADER + MAX_TEXT || p[0] != MAGIC ||
                p[2] <= 0 || p[3] < 0 || p[12] != p.length - HEADER || p[13] != 0 ||
                p[14] != 0 || p[15] != 0) return false;
        if (state ? p[1] != STATE : p[1] < COMMIT || p[1] > HIDE) return false;
        if (!state && p[1] != COMMIT && p[1] != COMPOSE && p[12] != 0) return false;
        for (int i = HEADER; i < p.length; ++i) if (p[i] < 0 || p[i] > 65535) return false;
        return true;
    }
    public static String text(int[] p) {
        char[] chars = new char[p[12]];
        for (int i = 0; i < chars.length; ++i) chars[i] = (char)p[HEADER + i];
        return new String(chars);
    }
}
