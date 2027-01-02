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
    static boolean users;
    static boolean locks;
    static boolean notifications;
    static boolean appops;
    static boolean webkit;
    static boolean jobs;
    static boolean power;
    static boolean windows;
    static boolean display;
    static boolean media;
    static boolean selected(String type) {
        if (media) return type.startsWith("Lcom/android/server/media/");
        if (display) return type.startsWith("Lcom/android/server/policy/keyguard/") ||
                type.matches("Lcom/android/server/(display/LocalDisplayAdapter|policy/PhoneWindowManager|power/PowerManagerService|dreams/DreamManagerService)([$].*)?;");
        if (windows) return type.startsWith("Lcom/android/server/wm/");
        if (power) return type.matches("Lcom/android/server/(DeviceIdleController|am/BatteryStatsService|content/SyncManager)([$].*)?;");
        if (jobs) return type.matches("Lcom/android/server/job/controllers/ConnectivityController([$].*)?;");
        if (webkit) return type.startsWith("Lcom/android/server/webkit/");
        if (appops) return type.startsWith("Lcom/android/server/appop/") ||
                type.matches("Lcom/android/server/policy/AppOpsPolicy([$].*)?;");
        if (notifications) return type.startsWith("Lcom/android/server/notification/");
        if (locks) return type.matches("Lcom/android/server/locksettings/LockSettingsService([$].*)?;");
        if (users) return type.matches("Lcom/android/server/am/UserController([$].*)?;");
        return type.matches("Lcom/android/server/am/(ActivityManagerService|ProcessList|ActiveServices)([$].*)?;");
    }
    static void check(ClassDef cls) {
        for (var method : cls.getMethods()) {
            if (method.getImplementation() == null) continue;
            for (var instruction : method.getImplementation().getInstructions())
                if (instruction instanceof ReferenceInstruction ref &&
                        ref.getReference().toString().toLowerCase(Locale.ROOT).contains("twoyi"))
                    throw new IllegalStateException("Private dependency in public class family: " + method);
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
        users = args[0].startsWith("users-");
        locks = args[0].startsWith("locks-");
        notifications = args[0].startsWith("notifications-");
        appops = args[0].startsWith("appops-");
        webkit = args[0].startsWith("webkit-");
        jobs = args[0].startsWith("jobs-");
        power = args[0].startsWith("power-");
        windows = args[0].startsWith("windows-");
        display = args[0].startsWith("display-");
        media = args[0].startsWith("media-");
        String mode = windows || display ? args[0].substring(8) : jobs ? args[0].substring(5) : appops || webkit ? args[0].substring(7) : notifications ? args[0].substring(14) :
                users || locks || power || media ? args[0].substring(6) : args[0];
        boolean extract = mode.equals("extract");
        if (!extract && !mode.equals("replace")) throw new IllegalArgumentException("mode");
        int count = media ? 194 : display ? 124 : windows ? 1265 : power ? 199 : jobs ? 10 : webkit ? 13 : appops ? 97 : notifications ? 232 : locks ? 28 : users ? 32 : 139;
        String dexName = media ? "classes15.dex" : display ? "classes14.dex" : windows ? "classes13.dex" : power ? "classes12.dex" : jobs ? "classes11.dex" : webkit ? "classes10.dex" : appops ? "classes9.dex" : notifications ? "classes8.dex" : locks ? "classes7.dex" : users ? "classes6.dex" : "classes5.dex";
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
            if (old.size() != (media ? 194 : display ? 124 : windows ? extract ? 1265 : 1268 : power ? 199 : jobs ? 10 : webkit ? 13 : appops ? 97 : notifications ? 232 : locks ? 28 : users ? 32 : extract ? 139 : 141))
                throw new IllegalStateException("Unexpected class family size: " + old.size());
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
                if (replacements.size() != count) throw new IllegalStateException("Incomplete lifecycle patch");
                var removed = new HashSet<>(old); removed.removeAll(replacements);
                if (!removed.equals(windows ? Set.of(
                        "Lcom/android/server/wm/HostMessenger;",
                        "Lcom/android/server/wm/HostMessenger$$ExternalSyntheticLambda0;",
                        "Lcom/android/server/wm/TwoyiBootCompletionPolicy;") : users || locks || notifications || appops || webkit || jobs || power || display || media ? Set.of() : Set.of(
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
                                throw new IllegalStateException("Retained removed family reference: " + method +
                                        " => " + ref.getReference());
                    }
                }
                if (input.getEntry(dexName) != null) throw new IllegalStateException(dexName + " exists");
                var item = new ZipEntry(dexName); item.setTime(0);
                jar.putNextEntry(item); Files.copy(Path.of(args[3]), jar); jar.closeEntry();
            }
        }
        System.out.println((extract ? "Public" : "Removed old") +
                (media ? " media package" : display ? " display/power/keyguard families" : windows ? " window-management package" : power ? " idle/battery/sync families" : jobs ? " job connectivity controller" : webkit ? " WebView package" : appops ? " AppOps package and policy" : notifications ? " notification package" : locks ? " LockSettingsService" : users ? " UserController" : " process family") + " classes=" + old.size());
    }
}
