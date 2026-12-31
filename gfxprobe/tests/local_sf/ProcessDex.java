// SPDX-License-Identifier: Apache-2.0
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.*;
import java.util.zip.*;
import org.jf.dexlib2.Opcodes;
import org.jf.dexlib2.dexbacked.DexBackedDexFile;
import org.jf.dexlib2.iface.ClassDef;
import org.jf.dexlib2.iface.instruction.ReferenceInstruction;
import org.jf.dexlib2.writer.io.FileDataStore;
import org.jf.dexlib2.writer.pool.DexPool;

/** Replace complete class families and check references to removed definitions. */
final class ProcessDex {
    static boolean selected(String type) {
        return type.matches("Lcom/android/server/am/(ActivityManagerService|ProcessList|ActiveServices)([$].*)?;");
    }
    static void check(ClassDef cls) {
        for (var method : cls.getMethods()) {
            if (method.getImplementation() == null) continue;
            for (var instruction : method.getImplementation().getInstructions())
                if (instruction instanceof ReferenceInstruction ref &&
                        ref.getReference().toString().toLowerCase(Locale.ROOT).contains("twoyi"))
                    throw new IllegalStateException("Private dependency in public process family: " + method);
        }
    }
    static void write(DexPool pool, Path path) throws Exception {
        var out = new FileDataStore(path.toFile());
        try { pool.writeTo(out); } finally { out.close(); }
    }
    static Set<String> members(ClassDef cls) {
        var result = new HashSet<String>();
        cls.getFields().forEach(f -> result.add(f.toString()));
        cls.getMethods().forEach(m -> result.add(m.toString()));
        return result;
    }
    public static void main(String[] args) throws Exception {
        boolean extract = args[0].equals("extract");
        if (!extract && !args[0].equals("replace")) throw new IllegalArgumentException("mode");
        var opcodes = Opcodes.forApi(29);
        var all = new HashSet<String>();
        var old = new HashSet<String>();
        var removedMembers = new HashSet<String>();
        var retained = new ArrayList<ClassDef>();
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
                var kept = new DexPool(opcodes);
                for (var cls : dex.getClasses()) {
                    if (!all.add(cls.getType())) throw new IllegalStateException("Duplicate class " + cls.getType());
                    if (selected(cls.getType())) {
                        old.add(cls.getType()); removedMembers.addAll(members(cls));
                        if (extract) { check(cls); pool.internClass(cls); }
                    } else if (!extract) { retained.add(cls); kept.internClass(cls); }
                }
                if (!extract) {
                    Path temp = Files.createTempFile(output.getParent(), "process-", ".dex");
                    try {
                        write(kept, temp);
                        var item = new ZipEntry(entry.getName()); item.setTime(0);
                        jar.putNextEntry(item); Files.copy(temp, jar); jar.closeEntry();
                    } finally { Files.deleteIfExists(temp); }
                }
            }
            if (old.size() != (extract ? 139 : 141))
                throw new IllegalStateException("Unexpected process class set: " + old.size());
            if (extract) write(pool, output);
            else {
                var patch = new DexBackedDexFile(opcodes, Files.readAllBytes(Path.of(args[3])));
                var replacements = new HashSet<String>();
                for (var cls : patch.getClasses()) {
                    if (!selected(cls.getType()) || !old.contains(cls.getType()) ||
                            !replacements.add(cls.getType()))
                        throw new IllegalStateException("Unexpected replacement " + cls.getType());
                    check(cls); removedMembers.removeAll(members(cls));
                }
                if (replacements.size() != 139) throw new IllegalStateException("Incomplete process patch");
                var removed = new HashSet<>(old); removed.removeAll(replacements);
                if (!removed.equals(Set.of(
                        "Lcom/android/server/am/ActivityManagerService$EarlySystemUserHomeStarter;",
                        "Lcom/android/server/am/ActivityManagerService$$ExternalSyntheticLambda39;")))
                    throw new IllegalStateException("Unexpected removed classes " + removed);
                for (var cls : retained) {
                    if (removed.contains(cls.getSuperclass()) || cls.getInterfaces().stream().anyMatch(removed::contains))
                        throw new IllegalStateException("Retained removed parent " + cls.getType());
                    for (var method : cls.getMethods()) {
                        if (method.getImplementation() == null) continue;
                        for (var insn : method.getImplementation().getInstructions())
                            if (insn instanceof ReferenceInstruction ref &&
                                    (removedMembers.contains(ref.getReference().toString()) ||
                                     removed.contains(ref.getReference().toString())))
                                throw new IllegalStateException("Retained removed process reference: " + method +
                                        " => " + ref.getReference());
                    }
                }
                if (input.getEntry("classes5.dex") != null) throw new IllegalStateException("classes5 exists");
                var item = new ZipEntry("classes5.dex"); item.setTime(0);
                jar.putNextEntry(item); Files.copy(Path.of(args[3]), jar); jar.closeEntry();
            }
        }
        System.out.println((extract ? "Public" : "Removed old") + " process family classes=" + old.size());
    }
}
