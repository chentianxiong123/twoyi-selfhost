// SPDX-License-Identifier: Apache-2.0
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.iface.instruction.ReferenceInstruction;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Audit the complete replacement and extract the fixed public Binder ABI. */
final class WifiDex {
    public static void main(String[] args) throws Exception {
        boolean extract = args[0].equals("extract");
        boolean inventory = args[0].equals("inventory");
        if (!extract && !inventory && !args[0].equals("audit")) throw new IllegalArgumentException("mode");
        var pool = new DexPool(Opcodes.forApi(29));
        var classes = new TreeSet<String>();
        int selected = 0;
        try (var z = new ZipFile(args[1])) {
            for (var e : Collections.list(z.entries())) {
                if (!e.getName().matches("classes[0-9]*\\.dex")) continue;
                var dex = new DexBackedDexFile(Opcodes.forApi(29), z.getInputStream(e).readAllBytes());
                for (var c : dex.getClasses()) {
                    if (!classes.add(c.getType())) throw new IllegalStateException("Duplicate Wi-Fi class");
                    if (extract) {
                        if (c.getType().matches("Landroid/net/wifi/IWifi(Manager|Scanner)(\\$[^;]+)?;")) {
                            pool.internClass(c);
                            selected++;
                        }
                    } else if (!inventory) {
                        check(c.getType());
                        if (c.getSuperclass() != null) check(c.getSuperclass());
                        c.getInterfaces().forEach(WifiDex::check);
                        for (var f : c.getFields()) check(f.toString());
                        for (var m : c.getMethods()) {
                            check(m.toString());
                            if (m.getImplementation() != null)
                                for (var i : m.getImplementation().getInstructions())
                                    if (i instanceof ReferenceInstruction r) check(r.getReference().toString());
                        }
                    }
                }
            }
        }
        if (extract) {
            if (selected != 8) throw new IllegalStateException("Unexpected Wi-Fi ABI");
            var out = new FileDataStore(Path.of(args[2]).toFile());
            try { pool.writeTo(out); } finally { out.close(); }
        } else Files.write(Path.of(args[2]), classes);
        System.out.println("Wi-Fi " + args[0] + " classes=" + classes.size());
    }
    static void check(String ref) {
        if (ref.toLowerCase(Locale.ROOT).contains("twoyi"))
            throw new IllegalStateException("Retained private Wi-Fi reference: " + ref);
    }
}
