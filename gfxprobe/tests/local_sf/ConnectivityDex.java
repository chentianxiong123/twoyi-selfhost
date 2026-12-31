// SPDX-License-Identifier: Apache-2.0
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.iface.ClassDef;
import org.jf.dexlib2.iface.instruction.ReferenceInstruction;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Select the public Binder ABI and remove the complete old connectivity implementation. */
final class ConnectivityDex {
    static final String INIT = "Lcom/android/server/ConnectivityServiceInitializer;";
    static boolean api(String type) { return type.startsWith("Landroid/net/IConnectivityManager"); }
    static boolean obsolete(String type) {
        for (String prefix : List.of("Lcom/android/server/TwoyiOfflineConnectivityService",
                "Lcom/android/server/TwoyiNetworkValidator"))
            if (type.equals(prefix + ";") || type.startsWith(prefix + "$")) return true;
        return false;
    }
    static void check(String ref) {
        if (ref.contains("Lcom/android/server/TwoyiOfflineConnectivityService") ||
                ref.contains("Lcom/android/server/TwoyiNetworkValidator"))
            throw new IllegalStateException("Retained obsolete connectivity reference: " + ref);
    }
    static void check(ClassDef cls) {
        if (cls.getSuperclass() != null) check(cls.getSuperclass());
        cls.getInterfaces().forEach(ConnectivityDex::check);
        for (var f : cls.getFields()) check(f.getType());
        for (var m : cls.getMethods()) {
            check(m.getReturnType()); m.getParameterTypes().forEach(t -> check(t.toString()));
            if (m.getImplementation() != null)
                for (var i : m.getImplementation().getInstructions())
                    if (i instanceof ReferenceInstruction r) check(r.getReference().toString());
        }
    }
    static byte[] bytes(DexPool pool, Path parent) throws Exception {
        Path temp = Files.createTempFile(parent, "connectivity-", ".dex");
        var out = new FileDataStore(temp.toFile());
        try { pool.writeTo(out); out.close(); return Files.readAllBytes(temp); }
        finally { out.close(); Files.deleteIfExists(temp); }
    }
    public static void main(String[] args) throws Exception {
        String mode = args[0]; boolean extract = mode.equals("extract-api") || mode.equals("extract-init");
        boolean framework = mode.equals("framework");
        if (!extract && !framework && !mode.equals("service")) throw new IllegalArgumentException("mode");
        Path output = Path.of(args[2]); var opcodes = Opcodes.forApi(29);
        var chosen = new TreeSet<String>(); var seen = new HashSet<String>();
        var removed = new TreeSet<String>(); var pool = new DexPool(opcodes);
        try (var input = new ZipFile(args[1]);
                var jar = extract ? null : new ZipOutputStream(Files.newOutputStream(output))) {
            for (var entry : Collections.list(input.entries())) {
                if (!entry.getName().matches("classes[0-9]*\\.dex")) {
                    if (!extract) {
                        var item = new ZipEntry(entry.getName()); item.setTime(0); jar.putNextEntry(item);
                        try (var in = input.getInputStream(entry)) { in.transferTo(jar); } jar.closeEntry();
                    }
                    continue;
                }
                var dex = new DexBackedDexFile(opcodes, input.getInputStream(entry).readAllBytes());
                var retained = new DexPool(opcodes);
                for (var cls : dex.getClasses()) {
                    String type = cls.getType();
                    if (!seen.add(type)) throw new IllegalStateException("Duplicate class " + type);
                    boolean select = mode.equals("extract-api") || framework ? api(type) : INIT.equals(type);
                    if (select) { chosen.add(type); if (extract) pool.internClass(cls); }
                    else if (!framework && obsolete(type)) removed.add(type);
                    else if (!extract) { if (!framework) check(cls); retained.internClass(cls); }
                }
                if (!extract) {
                    var item = new ZipEntry(entry.getName()); item.setTime(0); jar.putNextEntry(item);
                    jar.write(bytes(retained, output.getParent())); jar.closeEntry();
                }
            }
            if (chosen.size() != ((framework || mode.equals("extract-api")) ? 4 : 1))
                throw new IllegalStateException("Unexpected connectivity selection " + chosen);
            if (extract) Files.write(output, bytes(pool, output.getParent()));
            else {
                var patch = new DexBackedDexFile(opcodes, Files.readAllBytes(Path.of(args[3])));
                var expected = new HashSet<>(chosen);
                if (!framework) expected.add("Lio/androidcontainer/server/ConnectivityBinder;");
                for (var cls : patch.getClasses()) {
                    if (!expected.remove(cls.getType())) throw new IllegalStateException("Unexpected replacement " + cls.getType());
                    if (!framework) check(cls);
                }
                if (!expected.isEmpty() || (!framework && removed.size() != 23))
                    throw new IllegalStateException("Incomplete connectivity replacement " + expected + removed);
                String name = "classes2.dex";
                for (int i = 2; input.getEntry(name) != null; i++) name = "classes" + (i + 1) + ".dex";
                var item = new ZipEntry(name); item.setTime(0); jar.putNextEntry(item);
                Files.copy(Path.of(args[3]), jar); jar.closeEntry();
                Files.write(Path.of(args[4]), removed);
            }
        }
        System.out.println("Connectivity " + mode + " selected=" + chosen.size() + " removed=" + removed.size());
    }
}
