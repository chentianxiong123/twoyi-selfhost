// SPDX-License-Identifier: Apache-2.0
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Collections;
import java.util.HashSet;
import java.util.Locale;
import java.util.zip.*;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.iface.instruction.ReferenceInstruction;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Select the public storage implementation and physically remove its old peers. */
final class ServicesDex {
    static boolean storage(String type) {
        return type.equals("Lcom/android/server/StorageManagerService;") ||
                type.startsWith("Lcom/android/server/StorageManagerService$") ||
                type.startsWith("Lcom/android/server/storage/");
    }

    static void write(DexPool pool, Path path) throws Exception {
        var out = new FileDataStore(path.toFile());
        try { pool.writeTo(out); } finally { out.close(); }
    }

    public static void main(String[] args) throws Exception {
        boolean extract = args[0].equals("extract");
        if (!extract && !args[0].equals("replace")) throw new IllegalArgumentException("mode");
        var opcodes = Opcodes.forApi(29);
        var selected = new HashSet<String>();
        var all = new HashSet<String>();
        var pool = new DexPool(opcodes);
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
                    if (storage(type)) {
                        selected.add(type);
                        if (extract) {
                            for (var method : cls.getMethods()) {
                                if (method.getImplementation() == null) continue;
                                for (var instruction : method.getImplementation().getInstructions())
                                    if (instruction instanceof ReferenceInstruction ref &&
                                            ref.getReference().toString().toLowerCase(Locale.ROOT).contains("twoyi"))
                                        throw new IllegalStateException("Sample dependency in public storage: " + method);
                            }
                            pool.internClass(cls);
                        }
                    } else if (!extract) retained.internClass(cls);
                }
                if (!extract) {
                    Path temp = Files.createTempFile(output.getParent(), "services-", ".dex");
                    try {
                        write(retained, temp);
                        var item = new ZipEntry(entry.getName()); item.setTime(0);
                        jar.putNextEntry(item); Files.copy(temp, jar); jar.closeEntry();
                    } finally { Files.deleteIfExists(temp); }
                }
            }
            if (selected.size() != 68) throw new IllegalStateException("Unexpected storage family: " + selected);
            if (extract) write(pool, output);
            else {
                var patch = new DexBackedDexFile(opcodes, Files.readAllBytes(Path.of(args[3])));
                var replacements = new HashSet<String>();
                for (var cls : patch.getClasses()) {
                    if (!storage(cls.getType()) || !replacements.add(cls.getType()))
                        throw new IllegalStateException("Unexpected replacement " + cls.getType());
                }
                if (!replacements.equals(selected))
                    throw new IllegalStateException("Public and old storage class sets differ");
                if (input.getEntry("classes3.dex") != null) throw new IllegalStateException("classes3 exists");
                var item = new ZipEntry("classes3.dex"); item.setTime(0);
                jar.putNextEntry(item); Files.copy(Path.of(args[3]), jar); jar.closeEntry();
            }
        }
        System.out.println((extract ? "Public" : "Replaced") + " storage classes=" + selected.size());
    }
}
