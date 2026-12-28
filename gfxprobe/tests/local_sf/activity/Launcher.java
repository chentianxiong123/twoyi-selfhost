package io.androidcontainer.runtime;

import android.app.*;
import android.content.*;
import android.content.pm.*;
import android.content.res.*;
import android.graphics.*;
import android.os.*;
import android.system.Os;
import android.view.*;
import android.widget.FrameLayout;
import dalvik.system.PathClassLoader;
import java.io.File;
import java.lang.reflect.*;
import java.nio.*;
import java.util.*;

// Android 13 only. Everything here, including ActivityThread, is in guest ART.
public final class Launcher {
    static final String APK = "/data/target.apk";
    static Class<?> type(String name) throws Exception { return Class.forName("android." + name); }
    static Class<?> owner(Object o) { return o instanceof Class ? (Class<?>)o : o.getClass(); }
    static Field field(Object o, String name) throws Exception {
        for (Class<?> c = owner(o); c != null; c = c.getSuperclass()) {
            try { Field f = c.getDeclaredField(name); f.setAccessible(true); return f; }
            catch (NoSuchFieldException e) { /* inherited */ }
        }
        throw new NoSuchFieldException(name);
    }
    static Object get(Object o, String key) throws Exception { return field(o,key).get(o); }
    static void set(Object o, String key, Object v) throws Exception { field(o,key).set(o,v); }
    static Object create(String name, Object... args) throws Exception {
        for (Constructor<?> c : type(name).getDeclaredConstructors()) if (matches(c,args)) {
            c.setAccessible(true); return c.newInstance(args);
        }
        throw new NoSuchMethodException(name);
    }
    static boolean matches(Executable member, Object[] args) {
        Class<?>[] params = member.getParameterTypes();
        if (params.length != args.length) return false;
        for (int i=0; i<args.length; ++i) {
            Class<?> t = params[i];
            if (args[i] == null) { if (t.isPrimitive()) return false; continue; }
            if (t.isPrimitive()) t = Array.get(Array.newInstance(t,1),0).getClass();
            if (!t.isInstance(args[i])) return false;
        }
        return true;
    }
    static Object call(Object o, String name, Object... args) throws Exception {
        for (Method m : owner(o).getDeclaredMethods()) if (m.getName().equals(name) && matches(m,args)) {
            m.setAccessible(true); return m.invoke(o,args);
        }
        throw new NoSuchMethodException(name);
    }
    static Object display;
    private final SurfaceControl layer;
    private static Object thread, loaded, compat;
    static ApplicationInfo app;
    static ActivityInfo info;
    private static final Map<ComponentName, ActivityInfo> activities = new HashMap<>();
    private static final Map<ComponentName, ServiceInfo> servicesByName = new HashMap<>();
    // Private to this ART session. Never query or mutate the phone clipboard.
    private static ClipData clip;
    private static String clipSource;
    private static final Set<Object> clipListeners = new LinkedHashSet<>();
    private static void changeClip(ClipData value, String source) throws Exception {
        clip = value;
        clipSource = source;
        for (Object listener : new ArrayList<>(clipListeners)) call(listener,"dispatchPrimaryClipChanged");
    }
    private static Object parsed;
    private static android.os.storage.StorageVolume volume;

    @SuppressWarnings("unchecked")
    private static void storage() throws Exception {
        File external = new File(app.dataDir,"external");
        if (!external.mkdirs() && !external.isDirectory()) throw new IllegalStateException("private volume");
        volume = (android.os.storage.StorageVolume)create("os.storage.StorageVolume", "emulated;0",
                external, external, "Local", true, false, true, false, false, 0L,
                android.os.Process.myUserHandle(), android.os.storage.StorageManager.UUID_DEFAULT,
                null, Environment.MEDIA_MOUNTED);
        Map<String,IBinder> cache = (Map<String,IBinder>)get(type("os.ServiceManager"),"sCache");
        // InsetsController consults ImeTracing even when tearing down a
        // non-text window. The guest has no keyboard or tracing service.
        cache.put("input_method", ((IInterface)service("com.android.internal.view.IInputMethodManager")).asBinder());
        cache.put("clipboard", ((IInterface)service("content.IClipboard")).asBinder());
        cache.put("mount", ((IInterface)service("os.storage.IStorageManager")).asBinder());
    }
    private static final class Entry {
        final IBinder token = new Binder();
        final Object record;
        final ActivityInfo info;
        Activity activity;

        Entry(Intent intent) throws Exception {
            info = activities.get(intent.getComponent());
            record = create("app.ActivityThread$ActivityClientRecord");
            set(record,"token",token); set(record,"activityInfo",info); set(record,"packageInfo",loaded);
            set(record,"intent",intent); set(record,"compatInfo",compat);
            set(record,"overrideConfig",new Configuration());
        }
        void state(String event, int expected) throws Exception {
            int actual = (int)call(record,"getLifecycleState");
            System.err.println("Launcher: " + event + " state=" + actual + " " + activity);
            if (actual != expected) throw new IllegalStateException(event + ": " + actual);
        }
        void destroy(String reason) throws Exception {
            call(thread,"performDestroyActivity",record,true,0,false,reason);
            state("destroyed",6);
            if (!activity.isDestroyed()) throw new IllegalStateException("destroy");
        }
    }
    private static final ArrayDeque<Entry> stack = new ArrayDeque<>();
    private static Handler ui;
    private static Launcher current;
    private static Intent redirect;
    private static Entry top() { return stack.getLast(); }
    static IBinder topToken() { return stack.isEmpty() ? null : top().token; }
    private interface Transition { void run() throws Exception; }
    private static void enqueue(Transition transition) {
        ui.post(() -> {
            if (current.closed) return;
            try { transition.run(); }
            catch (Exception ex) { throw new IllegalStateException("Activity transition",ex); }
        });
    }

    private static <T extends ComponentInfo> void indexComponents(Object pkg, String key, Map<ComponentName,T> target, Class<T> cls) throws Exception {
        for (Object entry : (List<?>)get(pkg,key)) {
            T component = cls.cast(get(entry,"info"));
            component.metaData = (Bundle)get(entry,"metaData");
            target.put(new ComponentName(component.packageName, component.name), component);
        }
    }
    private static int startLocal(Object[] args) {
        for (Object arg : args) if (arg instanceof Intent) {
            Intent intent = new Intent((Intent)arg);
            ActivityInfo target = activities.get(intent.getComponent());
            if (target == null || !target.enabled) return -92; // START_CLASS_NOT_FOUND
            // Collapse a launcher alias that starts its replacement and finishes
            // before we have a window. Runtime starts always post one transaction.
            if (current == null && redirect == null) redirect = intent;
            else enqueue(() -> current.push(intent));
            return 0;
        }
        throw new IllegalArgumentException("Missing intent");
    }
    private static boolean finishLocal(Object token) {
        if (stack.isEmpty() || top().token != token) return false;
        if (current == null) return redirect != null;
        Entry entry = top();
        enqueue(() -> current.finish(entry));
        return true;
    }
    // Local adapters for the single display and one parsed application. No
    // forwarding to Android services on the phone. Fail on unknown operations.
    static Object service(String name) throws Exception {
        Class<?> iface = name.startsWith("com.android.") ? Class.forName(name) : type(name);
        Binder binder = new Binder();
        Object proxy = Proxy.newProxyInstance(iface.getClassLoader(), new Class<?>[]{iface}, (p,m,a) -> {
            switch (m.getName()) {
                case "call":
                    if ("LIST_config".equals(a[2])) {
                        Bundle values = new Bundle();
                        values.putSerializable("value", new HashMap<String,String>());
                        return values;
                    }
                    return Bundle.EMPTY;
                case "asBinder": return binder;
                // Guest settings are immutable; observers never have changes to receive.
                case "registerContentObserver": case "unregisterContentObserver": return null;
                case "getPrimaryClip": return clip;
                case "getPrimaryClipDescription": return clip == null ? null : clip.getDescription();
                case "getPrimaryClipSource": return clipSource;
                case "hasPrimaryClip": return clip != null;
                case "hasClipboardText": return clip != null && clip.getItemCount() > 0 &&
                        !android.text.TextUtils.isEmpty(clip.getItemAt(0).getText());
                case "setPrimaryClip": changeClip((ClipData)a[0],app.packageName); return null;
                case "clearPrimaryClip": changeClip(null,null); return null;
                case "addPrimaryClipChangedListener": clipListeners.add(a[0]); return null;
                case "removePrimaryClipChangedListener": clipListeners.remove(a[0]); return null;
                case "getSplitPermissions": return Collections.emptyList();
                case "getInputDeviceIds": return new int[0];
                case "getDisplayInfo": return display;
                case "getDisplayIds": return new int[]{0};
                case "hashCode": return System.identityHashCode(p);
                case "equals": return p == a[0];
                case "toString": return "Local " + name;
                case "getApplicationInfo": return app.packageName.equals(a[0]) ? app : null;
                case "getActivityInfo": return activities.get(a[0]);
                case "getVolumeList": return new android.os.storage.StorageVolume[]{volume};
                case "getServiceInfo": return servicesByName.get(a[0]);
                case "startActivity": return startLocal(a);
                case "finishActivity": return finishLocal(a[0]);
                case "onBackPressed":
                    if (!stack.isEmpty() && top().token == a[0]) call(a[1],"requestFinish");
                    return null;
                case "getComponentEnabledSetting": return PackageManager.COMPONENT_ENABLED_STATE_DEFAULT;
                case "getRequestedOrientation": return top().info.screenOrientation;
                case "getTaskForActivity":
                    // A single local task. onlyRoot excludes covered and visible children.
                    for (Entry entry : stack) {
                        if (entry.token == a[0]) return 1;
                        if ((boolean)a[1]) break;
                    }
                    return -1;
                case "isTopOfTask": return !stack.isEmpty() && top().token == a[0];
                case "isInMultiWindowMode": case "isInPictureInPictureMode": return false;
                case "getPackageInfo":
                    if (!app.packageName.equals(a[0])) return null;
                    PackageInfo pi = new PackageInfo(); pi.applicationInfo=app; pi.packageName=app.packageName;
                    pi.versionName = (String)get(parsed,"mVersionName");
                    pi.setLongVersionCode((Integer)get(parsed,"mVersionCode"));
                    if ((((Number)a[1]).longValue() & PackageManager.GET_ACTIVITIES) != 0) pi.activities = activities.values().toArray(new ActivityInfo[0]);
                    return pi;
                case "getPackagesForUid": return Integer.valueOf(app.uid).equals(a[0]) ? new String[]{app.packageName} : null;
                case "checkPermission": case "checkUidPermission": return PackageManager.PERMISSION_DENIED;
                case "getPreferredWideGamutColorSpaceId": case "getDisplayId": return 0;
                case "hasSystemFeature": case "hasNavigationBar": case "getInTouchMode":
                case "isImeTraceEnabled": case "areNavigationRepeatSoundEffectsEnabled": return false;
                case "queryProperty": case "setTaskDescription": case "playSoundEffect":
                case "registerCallbackWithEventMask": case "activityDestroyed": return null;
                default:
                    if (current != null && name.equals("view.IWindowSession"))
                        return current.panels.invoke(m.getName(),a);
                    throw new UnsupportedOperationException(name + "." + m.getName());
            }
        });
        binder.attachInterface((IInterface)proxy,iface.getName());
        return proxy;
    }
    static void services() throws Exception {
        set(ContentResolver.class,"sContentService",service("content.IContentService"));
        display = create("view.DisplayInfo");
        set(display,"name","Local display"); set(display,"uniqueId","local:0");
        for (String f : new String[]{"appWidth","logicalWidth","smallestNominalAppWidth","largestNominalAppWidth"}) set(display,f,480);
        for (String f : new String[]{"appHeight","logicalHeight","smallestNominalAppHeight","largestNominalAppHeight"}) set(display,f,800);
        set(display,"logicalDensityDpi",200); set(display,"physicalXDpi",200f); set(display,"physicalYDpi",200f);
        set(display,"state",Display.STATE_ON); set(display,"modeId",1); set(display,"defaultModeId",1);
        set(display,"supportedModes",new Display.Mode[]{(Display.Mode)create("view.Display$Mode",1,480,800,60f,new float[0])});
        set(type("hardware.display.DisplayManagerGlobal"),"sInstance", create("hardware.display.DisplayManagerGlobal",service("hardware.display.IDisplayManager")));
        call(type("hardware.input.InputManager"),"resetInstance", service("hardware.input.IInputManager"));
        set(type("view.WindowManagerGlobal"),"sWindowSession",service("view.IWindowSession"));
        set(type("view.WindowManagerGlobal"),"sWindowManagerService",service("view.IWindowManager"));
        set(type("app.ActivityThread"),"sPackageManager",service("content.pm.IPackageManager"));
        set(type("app.ActivityThread"),"sPermissionManager",service("permission.IPermissionManager"));
        call(type("app.ActivityClient"),"setActivityClientController",service("app.IActivityClientController"));
        set(get(ActivityManager.class,"IActivityManagerSingleton"),"mInstance",service("app.IActivityManager"));
        set(get(type("app.ActivityTaskManager"),"IActivityTaskManagerSingleton"),"mInstance",service("app.IActivityTaskManager"));
    }
    static Activity start() throws Exception {
        thread = create("app.ActivityThread");
        set(thread,"sCurrentActivityThread",thread);
        services();
        call(Typeface.class,"loadPreinstalledSystemFontMap");
        Object settings = service("content.IContentProvider");
        for (String table : new String[]{"Global", "Secure", "System", "Config"}) {
            Object cache = get(type("provider.Settings$" + table),"sNameValueCache");
            set(get(cache,"mProviderHolder"),"mContentProvider",settings);
        }
        Object pkg = call(create("content.pm.PackageParser"),"parsePackage",new File(APK),0);
        parsed = pkg;
        indexComponents(pkg,"activities",activities,ActivityInfo.class);
        indexComponents(pkg,"services",servicesByName,ServiceInfo.class);
        for (Object entry : (List<?>)get(pkg,"activities")) {
            for (Object raw : (List<?>)get(entry,"intents")) {
                IntentFilter filter = (IntentFilter)raw;
                ActivityInfo candidate = (ActivityInfo)get(entry,"info");
                if (filter.hasAction(Intent.ACTION_MAIN) && filter.hasCategory(Intent.CATEGORY_LAUNCHER) && candidate.enabled && candidate.exported) {
                    info = candidate; break;
                }
            }
            if (info != null) break;
        }
        if (info == null || !info.applicationInfo.enabled) throw new IllegalArgumentException("No launcher activity");
        app = info.applicationInfo;
        app.metaData = (Bundle)get(pkg,"mAppMetaData");
        app.uid = android.os.Process.myUid(); app.sourceDir = app.publicSourceDir = APK;
        String profile = new String(java.nio.file.Files.readAllBytes(new File("/data/profile").toPath()),
                java.nio.charset.StandardCharsets.US_ASCII);
        if (!profile.matches("[a-f0-9]{64}")) throw new IllegalArgumentException("Invalid profile");
        app.dataDir = "/data/user/0/" + profile + "/" + app.packageName;
        app.nativeLibraryDir = "/data/lib";
        if (!new File(app.dataDir).isDirectory()) throw new IllegalStateException(app.dataDir);
        storage();
        System.err.println("Launcher: MAIN " + app.packageName + "/" + info.name);
        Configuration cfg = new Configuration(); cfg.setToDefaults(); cfg.setLocale(Locale.US);
        cfg.densityDpi=200; cfg.screenWidthDp=384; cfg.screenHeightDp=640; cfg.smallestScreenWidthDp=384;
        cfg.orientation=Configuration.ORIENTATION_PORTRAIT; cfg.screenLayout=Configuration.SCREENLAYOUT_SIZE_NORMAL;
        Object wc = get(cfg,"windowConfiguration");
        call(wc,"setBounds",new Rect(0,0,480,800)); call(wc,"setAppBounds",new Rect(0,0,480,800));
        call(wc,"setMaxBounds",new Rect(0,0,480,800)); call(wc,"setWindowingMode",1);
        Object config = create("app.ConfigurationController",thread);
        set(thread,"mConfigurationController",config);
        call(config,"setConfiguration",cfg); call(config,"setCompatConfiguration",cfg);
        compat = get(type("content.res.CompatibilityInfo"),"DEFAULT_COMPATIBILITY_INFO");
        call(get(thread,"mResourcesManager"),"applyConfigurationToResources",cfg,compat);
        Object bind = create("app.ActivityThread$AppBindData");
        set(bind,"appInfo",app); set(bind,"processName",app.packageName); set(thread,"mBoundApplication",bind);
        Instrumentation inst = new Instrumentation(); set(thread,"mInstrumentation",inst); set(inst,"mThread",thread);
        loaded = call(thread,"getPackageInfoNoCheck",app,compat);
        set(bind,"info",loaded);
        PathClassLoader loader = new PathClassLoader(APK,ClassLoader.getSystemClassLoader().getParent());
        set(loaded,"mDefaultClassLoader",loader); set(loaded,"mClassLoader",loader);
        Thread.currentThread().setContextClassLoader(loader);
        Application application = (Application)call(loaded,"makeApplication",false,null);
        set(thread,"mInitialApplication",application); inst.callApplicationOnCreate(application);
        Intent intent = Intent.makeMainActivity(new ComponentName(app.packageName,info.name));
        for (int hop=0; hop<8; hop++) {
            Entry entry = launch(intent);
            if (redirect == null) return entry.activity;
            intent = redirect; redirect = null;
            if (!entry.activity.isFinishing()) {
                Intent next = intent;
                enqueue(() -> current.push(next));
                return entry.activity;
            }
            entry.destroy("startup redirect");
            stack.removeLast();
            System.err.println("Launcher: redirect to " + intent.getComponent());
        }
        throw new IllegalStateException("Too many startup redirects");
    }
    private static Entry launch(Intent intent) throws Exception {
        Entry entry = new Entry(intent);
        stack.addLast(entry);
        entry.activity = (Activity)call(thread,"performLaunchActivity",entry.record,null);
        Activity a = entry.activity;
        if (a == null) throw new IllegalStateException("performLaunchActivity returned null");
        System.err.println("Launcher: created " + a + " loader=" + a.getClassLoader());
        if (!a.isFinishing()) {
            call(thread,"handleStartActivity",entry.record,create("app.servertransaction.PendingTransactionActions"),null);
            if (!a.isFinishing()) {
                call(thread,"performResumeActivity",entry.record,true,"local");
                if (!a.isFinishing()) entry.state("resumed",3);
            }
        }
        return entry;
    }
    private final FrameLayout window;
    private boolean closed;
    private final Object root;
    private final LocalWindows panels;
    private final ParcelFileDescriptor step;
    private long down;
    private Launcher(Activity a) throws Exception {
        window = new FrameLayout(a);
        SurfaceControl.Builder builder = new SurfaceControl.Builder().setName(a.getPackageName());
        call(builder,"setContainerLayer");
        layer = builder.build();
        try (SurfaceControl.Transaction tx = new SurfaceControl.Transaction()) { tx.setLayer(layer,5).setVisibility(layer,true).apply(); }
        set(type("media.AudioManager"),"sService",service("media.IAudioService"));
        Class<?> imm = type("view.inputmethod.InputMethodManager");
        Object noIme = call(imm,"createStubInstance",0,Looper.getMainLooper());
        set(imm,"sInstance",noIme);
        call(get(imm,"sInstanceMap"),"put",0,noIme);
        Configuration config = a.getResources().getConfiguration();
        Object wm = create("view.WindowlessWindowManager",config,layer,null);
        panels = new LocalWindows(window,config,wm);
        root = create("view.ViewRootImpl",a,a.getDisplay(),wm,create("view.WindowlessWindowLayout"));
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(480,800,WindowManager.LayoutParams.TYPE_APPLICATION,0,PixelFormat.RGBA_8888);
        // No guest InputFlinger: dispatch the private stream on this ART main Looper.
        set(lp,"inputFeatures",get(WindowManager.LayoutParams.class,"INPUT_FEATURE_NO_INPUT_CHANNEL"));
        lp.setTitle(a.getPackageName());
        window.setLayoutParams(lp);
        View decor = a.getWindow().getDecorView();
        decor.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            public void onViewAttachedToWindow(View v) {
                System.err.println("Launcher: attached " + v.getClass().getName() + " root=" + root.getClass().getName());
            }
            public void onViewDetachedFromWindow(View v) {}
        });
        showTop();
        call(root,"setView",window,lp,null);
        step = ParcelFileDescriptor.adoptFd(Integer.parseInt(System.getenv("AC_STEP_FD")));
    }
    // ViewRootImpl.setView is single-use. Keep its surface and swap the
    // full-screen DecorView, retaining stopped activities and their view state.
    private void showTop() {
        panels.showOwner(topToken());
        View decor = top().activity.getWindow().getDecorView();
        if (decor.getParent() == null) window.addView(decor,new FrameLayout.LayoutParams(-1,-1));
        decor.setVisibility(View.VISIBLE);
    }
    private void push(Intent intent) throws Exception {
        Entry previous = top();
        call(thread,"performPauseActivityIfNeeded",previous.record,"covered");
        previous.state("paused",4);
        Entry next = launch(intent);
        if (!next.activity.isFinishing()) {
            previous.activity.getWindow().getDecorView().setVisibility(View.GONE);
            showTop();
        }
        call(thread,"performStopActivity",previous.token,false,"covered");
        previous.state("stopped",5);
    }
    private void finish(Entry entry) throws Exception {
        if (!stack.contains(entry)) return;
        boolean visible = entry == top();
        if (visible && stack.size() == 1) { close(); return; }
        window.removeView(entry.activity.getWindow().getDecorView());
        entry.destroy("finish");
        stack.remove(entry);
        if (visible) {
            Entry previous = top();
            call(thread,"performRestartActivity",previous.record,true);
            call(thread,"performResumeActivity",previous.record,true,"uncovered");
            previous.state("restored",3);
            showTop();
        }
    }
    private void touch(int action,int x,int y) {
        if (closed) return;
        Activity activity = top().activity;
        if (action == 4) {
            try {
                if (panels.back(SystemClock.uptimeMillis())) return;
                activity.onBackPressed();
                System.err.println("Launcher: back delivered to " + activity.getClass().getName());
            } catch (Exception ex) { throw new IllegalStateException("Guest back dispatch",ex); }
            return;
        }
        long now=SystemClock.uptimeMillis();
        if (action==0) down=now;
        MotionEvent e=MotionEvent.obtain(down,now,action,x,y,0);
        e.setSource(InputDevice.SOURCE_TOUCHSCREEN);
        try { if (!panels.dispatch(e)) activity.dispatchTouchEvent(e); }
        catch (Exception ex) { throw new IllegalStateException("Guest touch dispatch",ex); }
        finally { e.recycle(); }
    }
    private void close() throws Exception {
        closed = true;
        while (!stack.isEmpty()) {
            top().destroy("session closed");
            stack.removeLast();
        }
        if (Os.write(step.getFileDescriptor(),new byte[]{6},0,1) != 1)
            throw new IllegalStateException("short destroy acknowledgement");
    }
    private void readInput() {
        try {
            ByteBuffer msg = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN);
            for (int n=1;;n++) {
                msg.clear();
                if (Os.read(step.getFileDescriptor(),msg)!=16 || msg.getInt(0)!=n) throw new IllegalStateException("sequence");
                int action=msg.getInt(4)-1, x=msg.getInt(8), y=msg.getInt(12);
                if (action == -1) { enqueue(this::close); return; }
                ui.post(() -> touch(action,x,y));
            }
        } catch (Exception ex) { ex.printStackTrace(); System.exit(1); }
    }
    public static void main(String[] args) {
        try {
            Looper.prepareMainLooper();
            ui = new Handler(Looper.getMainLooper());
            // Only SurfaceFlinger owns the GLES bridge. All guest ViewRoots,
            // including those created by PopupWindow, draw via software Canvas.
            set(type("view.ThreadedRenderer"),"sRendererEnabled",false);
            Launcher session = new Launcher(start());
            current = session;
            new Thread(session::readInput,"LocalInput").start();
            Looper.loop();
        } catch (Throwable t) { t.printStackTrace(); System.exit(1); }
    }
}
