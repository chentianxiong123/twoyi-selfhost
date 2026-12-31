// SPDX-License-Identifier: Apache-2.0
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Collections;
import java.util.HashSet;
import java.util.TreeSet;
import java.util.zip.*;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.iface.ClassDef;
import org.jf.dexlib2.iface.instruction.ReferenceInstruction;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Remove obsolete sample services, not merely shadow their class definitions. */
final class NetworkDex {
    static final String SERVER = "Lcom/android/server/SystemServer;";
    static final String[] REMOVED = {"Lcom/android/server/TwoyiControlService",
        "Lcom/android/server/TwoyiOfflineNetworkManagementService",
        "Lcom/android/server/TwoyiOfflineVpnManagerService"};

    static boolean removed(String type) {
        for (String prefix : REMOVED)
            if (type.equals(prefix + ";") || type.startsWith(prefix + "$")) return true;
        return false;
    }

    static void check(String reference) {
        for (String prefix : REMOVED)
            if (reference.contains(prefix + ";") || reference.contains(prefix + "$"))
                throw new IllegalStateException("Retained reference to removed service: " + reference);
    }

    static void check(ClassDef cls) {
        if (cls.getSuperclass() != null) check(cls.getSuperclass());
        cls.getInterfaces().forEach(NetworkDex::check);
        for (var field : cls.getFields()) check(field.getType());
        for (var method : cls.getMethods()) {
            check(method.getReturnType());
            method.getParameterTypes().forEach(t -> check(t.toString()));
            if (method.getImplementation() == null) continue;
            for (var instruction : method.getImplementation().getInstructions())
                if (instruction instanceof ReferenceInstruction ref) check(ref.getReference().toString());
        }
    }

    static void write(DexPool pool, Path path) throws Exception {
        var out = new FileDataStore(path.toFile());
        try { pool.writeTo(out); } finally { out.close(); }
    }

    public static void main(String[] args) throws Exception {
        boolean extract = args[0].equals("extract");
        if (!extract && !args[0].equals("replace")) throw new IllegalArgumentException("mode");
        var opcodes = Opcodes.forApi(29);
        var all = new HashSet<String>();
        var deleted = new TreeSet<String>();
        var selected = new DexPool(opcodes);
        int servers = 0;
        Path output = Path.of(args[2]);
        try (var input = new ZipFile(args[1]);
             var jar = extract ? null : new ZipOutputStream(Files.newOutputStream(output))) {
            for (var entry : Collections.list(input.entries())) {
                if (!entry.getName().matches("classes[0-9]*\\.dex")) {
                    if (jar != null) {
                        var item = new ZipEntry(entry.getName()); item.setTime(0);
                        jar.putNextEntry(item);
                        try (var stream = input.getInputStream(entry)) { stream.transferTo(jar); }
                        jar.closeEntry();
                    }
                    continue;
                }
                var dex = new DexBackedDexFile(opcodes, input.getInputStream(entry).readAllBytes());
                var retained = new DexPool(opcodes);
                for (var cls : dex.getClasses()) {
                    String type = cls.getType();
                    if (!all.add(type)) throw new IllegalStateException("Duplicate input class " + type);
                    if (SERVER.equals(type)) {
                        servers++;
                        if (extract) selected.internClass(cls);
                    } else if (removed(type)) deleted.add(type);
                    else if (!extract) { check(cls); retained.internClass(cls); }
                }
                if (!extract) {
                    Path temp = Files.createTempFile(output.getParent(), "network-", ".dex");
                    try {
                        write(retained, temp);
                        var item = new ZipEntry(entry.getName()); item.setTime(0);
                        jar.putNextEntry(item); Files.copy(temp, jar); jar.closeEntry();
                    } finally { Files.deleteIfExists(temp); }
                }
            }
            if (servers != 1 || deleted.size() != 20)
                throw new IllegalStateException("Unexpected startup/services set: " + servers + " " + deleted);
            if (extract) write(selected, output);
            else {
                var patch = new DexBackedDexFile(opcodes, Files.readAllBytes(Path.of(args[3])));
                if (patch.getClasses().size() != 1 || !SERVER.equals(patch.getClasses().iterator().next().getType()))
                    throw new IllegalStateException("Unexpected startup patch");
                check(patch.getClasses().iterator().next());
                if (input.getEntry("classes4.dex") != null) throw new IllegalStateException("classes4 exists");
                var item = new ZipEntry("classes4.dex"); item.setTime(0);
                jar.putNextEntry(item); Files.copy(Path.of(args[3]), jar); jar.closeEntry();
                Files.write(Path.of(args[4]), deleted);
            }
        }
        System.out.println("Network startup classes=1 obsolete services removed=" + deleted.size());
    }
}
