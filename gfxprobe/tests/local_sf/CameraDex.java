import java.io.File;
import java.util.Collections;
import java.util.HashSet;
import java.util.zip.ZipFile;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Keep Camera JNI and its Java peers from one SDK build. No source or DEX is vendored. */
final class CameraDex {
    public static void main(String[] args) throws Exception {
        // The SDK framework uses DEX 039 (including hidden API metadata).
        Opcodes opcodes = Opcodes.forApi(29);
        DexPool pool = new DexPool(opcodes);
        HashSet<String> types = new HashSet<>();
        try (ZipFile framework = new ZipFile(args[0])) {
            for (var entry : Collections.list(framework.entries())) {
                if (!entry.getName().endsWith(".dex")) continue;
                try (var stream = framework.getInputStream(entry)) {
                    var dex = new DexBackedDexFile(opcodes, stream.readAllBytes());
                    for (var cls : dex.getClasses()) {
                        String type = cls.getType();
                        if (!type.equals("Landroid/hardware/Camera;") &&
                                !type.startsWith("Landroid/hardware/Camera$")) continue;
                        if (!types.add(type)) throw new IllegalStateException("Duplicate " + type);
                        pool.internClass(cls);
                    }
                }
            }
        }
        if (types.size() != 17 || !types.contains("Landroid/hardware/Camera;"))
            throw new IllegalStateException("Unexpected SDK Camera family: " + types);
        FileDataStore output = new FileDataStore(new File(args[1]));
        try { pool.writeTo(output); } finally { output.close(); }
    }
}
