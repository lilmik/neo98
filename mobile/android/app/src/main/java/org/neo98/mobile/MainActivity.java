// SPDX-License-Identifier: GPL-2.0-or-later
package org.neo98.mobile;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.view.Display;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Locale;
import java.util.concurrent.CancellationException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

import io.flutter.embedding.android.FlutterActivity;
import io.flutter.embedding.engine.FlutterEngine;
import io.flutter.plugin.common.MethodCall;
import io.flutter.plugin.common.MethodChannel;
import io.flutter.view.TextureRegistry;

/** Android supplies the private library, lifecycle and native texture to the shared Dart UI. */
public final class MainActivity extends FlutterActivity {
    static { System.loadLibrary("neo98"); }

    private static final int PICK_SYSTEM = 98;
    private static final int GENERATION = 0, RUNNING = 1, READY = 2, PAUSED = 3;
    private static final int WIDTH = 4, HEIGHT = 5, HALF_WIDTH = 6;
    private static final int BOOT_INVALID = 0, BOOT_MISSING_PROGRAM = 1, BOOT_NEW = 2, BOOT_RESUME = 3;
    private static final int EVENT_FRAME = 1, EVENT_READY = 2, EVENT_VOLUME = 3;
    private static final int EVENT_STOPPED = 4, EVENT_REBOOT = 5, EVENT_SURFACE = 6;
    private static final List<String> RESOLUTIONS = Arrays.asList("800 × 600", "1024 × 768", "50%", "80%", "原生分辨率");

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService libraryQueue = Executors.newSingleThreadExecutor();
    private MethodChannel channel;
    private FlutterEngine flutterEngine;
    private long host;
    private TextureRegistry.SurfaceProducer texture;
    private Surface surface;
    private boolean surfaceAllowed;
    private boolean resumed, focused;
    private boolean capturing, pointerLocked;
    private View captureView;
    private final CapturedKeyboard capturedKeyboard = new CapturedKeyboard();
    private int capturedButtons, flutterButtons;
    private float capturedX, capturedY, capturedVertical, capturedHorizontal;
    private String stopped = "";
    private String cpuMode;
    private int compatibility = 7;
    private Map<String, Object> volume = new HashMap<>();
    private MethodChannel.Result pendingPicker;
    private AtomicBoolean importCancellation;

    private static native void nativeCompatibility(int flags);
    private native long nativeCreate();
    private native void nativeDestroy(long host);
    private native long[] nativeStatus(long host);
    private native String nativeCpuMode(long host, boolean reuse);
    private native String[] nativeCatalog(long host);
    private native int nativeStart(long host, String id, String drive, int width, int height,
            String startup, String[] ids, String[] paths, Surface surface);
    private native void nativeSetSurface(long host, long generation, Surface surface, int width, int height);
    private native void nativeForeground(long host, boolean foreground);
    private native void nativePause(long host, boolean paused);
    private native void nativeRelease(long host);
    private native void nativeInput(long host, String method, long[] values);
    private native void nativeProgram(long host, String id);
    private native void nativeText(long host, byte[] text);
    private native boolean nativeFrame(long host, long generation, int width, int height, boolean half);
    private native boolean nativeReady(long host, long generation);
    private native boolean nativeEnd(long host, long generation);

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (BuildConfig.NEO98_PHYSICAL_TRIAL)
            getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        // Flutter draws focus for its own controls. Android's default highlight
        // otherwise tints the entire guest and toolbar after a hardware key.
        View flutterView = findViewById(FLUTTER_VIEW_ID);
        if (flutterView != null) {
            flutterView.setDefaultFocusHighlightEnabled(false);
            captureView = flutterView;
            captureView.setOnCapturedPointerListener(this::capturedPointer);
            // The framework propagates capture changes through the view tree.
            // A non-interactive observer leaves Flutter's own layout intact.
            ViewGroup content = findViewById(android.R.id.content);
            View observer = new View(this) {
                @Override public void onPointerCaptureChange(boolean hasCapture) {
                    super.onPointerCaptureChange(hasCapture);
                    pointerCaptureChanged(hasCapture);
                }
            };
            observer.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            content.addView(observer, new ViewGroup.LayoutParams(0, 0));
        }
    }

    @Override public void configureFlutterEngine(FlutterEngine engine) {
        super.configureFlutterEngine(engine);
        flutterEngine = engine;
        compatibility = getPreferences(MODE_PRIVATE).getInt("compatibility", 7) & 7;
        acquireHost();
        channel = new MethodChannel(engine.getDartExecutor().getBinaryMessenger(), "org.neo98/mobile");
        channel.setMethodCallHandler(this::handle);
    }

    private void acquireHost() {
        if (host != 0) return;
        host = nativeCreate();
        if (host != 0) {
            nativeCompatibility(compatibility);
            cpuMode = nativeCpuMode(host, getPreferences(MODE_PRIVATE).getBoolean("reuse", false));
            nativeForeground(host, resumed && focused);
            if (!active().isEmpty()) stopped = "Windows 已关闭";
        }
    }

    @Override public void cleanUpFlutterEngine(FlutterEngine engine) {
        closeHost();
        super.cleanUpFlutterEngine(engine);
    }

    // Flutter restores its overlay flags on resume. Hide only the top bar
    // here so the guest fullscreen toggle still owns bottom navigation.
    private void hideStatusBar() {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController bars = getWindow().getInsetsController();
            if (bars != null) {
                bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                bars.hide(WindowInsets.Type.statusBars());
            }
        } else {
            getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        }
    }

    @Override protected void onResume() {
        super.onResume();
        hideStatusBar();
        resumed = true;
        focused = hasWindowFocus();
        updateForeground();
    }

    @Override protected void onPause() {
        resumed = false;
        updateForeground();
        super.onPause();
    }

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideStatusBar();
        focused = hasFocus;
        updateForeground();
    }

    @Override protected void onDestroy() {
        closeHost();
        libraryQueue.shutdown();
        super.onDestroy();
    }

    private void updateForeground() {
        if (!resumed || !focused) setCapture(false);
        if (host != 0) nativeForeground(host, resumed && focused);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (host != 0) {
            CapturedKeyboard.Route route = capturedKeyboard.route(event, capturing,
                    (usage, down) -> nativeInput(host, "hardware", new long[]{usage, down ? 1 : 0}));
            if (route == CapturedKeyboard.Route.CAPTURED) return true;
            if (route == CapturedKeyboard.Route.ANDROID) return false;
        }
        return super.dispatchKeyEvent(event);
    }

    private void setCapture(boolean requested) {
        boolean enable = false;
        if (requested && host != 0 && resumed && focused) {
            long[] status = nativeStatus(host);
            enable = status[RUNNING] != 0 && status[READY] != 0 && status[PAUSED] == 0;
        }
        if (capturing != enable || requested) {
            capturedKeyboard.clear();
            resetCapturedMouse();
            flutterButtons = 0;
            if (host != 0) nativeRelease(host);
        }
        capturing = enable;
        if (captureView != null) {
            if (enable) {
                captureView.requestFocus();
                captureView.requestPointerCapture();
                pointerLocked = captureView.hasPointerCapture();
            } else {
                pointerLocked = false;
                captureView.releasePointerCapture();
            }
        }
        send("capture", captureState());
    }

    private void resetCapturedMouse() {
        capturedButtons = 0;
        capturedX = capturedY = capturedVertical = capturedHorizontal = 0;
    }

    private void pointerCaptureChanged(boolean locked) {
        if (locked && !capturing) {
            if (captureView != null) captureView.releasePointerCapture();
            return;
        }
        if (pointerLocked == locked) return;
        pointerLocked = locked;
        if (!locked) {
            if (capturedButtons != 0 && host != 0)
                nativeInput(host, "trackpad", new long[]{0, 0, flutterButtons});
            resetCapturedMouse();
        }
        send("capture", captureState());
    }

    private static float boundedMotion(float value) {
        return Float.isFinite(value) ? Math.max(-32767, Math.min(32767, value)) : 0;
    }

    private boolean capturedPointer(View view, MotionEvent event) {
        if (!capturing || host == 0 || !view.hasPointerCapture()) return false;
        // Raw touchpad capture can report contact positions instead of deltas.
        // Only the relative mouse source has the motion semantics we need.
        if (!event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)) {
            view.releasePointerCapture();
            return true;
        }
        if (!pointerLocked) pointerCaptureChanged(true);
        int action = event.getActionMasked();
        int buttons = action == MotionEvent.ACTION_CANCEL ? 0 : event.getButtonState() & 7;
        if (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_HOVER_MOVE) {
            for (int i = 0; i < event.getHistorySize(); ++i) {
                capturedX += boundedMotion(event.getHistoricalX(i));
                capturedY += boundedMotion(event.getHistoricalY(i));
            }
            capturedX += boundedMotion(event.getX());
            capturedY += boundedMotion(event.getY());
        }
        int dx = (int)boundedMotion(capturedX), dy = (int)boundedMotion(capturedY);
        capturedX -= dx;
        capturedY -= dy;
        if (dx != 0 || dy != 0 || capturedButtons != buttons) {
            capturedButtons = buttons;
            nativeInput(host, "trackpad", new long[]{dx, dy, buttons | flutterButtons});
        }
        if (action == MotionEvent.ACTION_SCROLL) {
            capturedVertical += boundedMotion(event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120);
            capturedHorizontal += boundedMotion(event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 120);
            int vertical = (int)capturedVertical, horizontal = (int)capturedHorizontal;
            capturedVertical -= vertical;
            capturedHorizontal -= horizontal;
            if (vertical != 0 || horizontal != 0)
                nativeInput(host, "scroll", new long[]{vertical, horizontal});
        }
        if (action == MotionEvent.ACTION_CANCEL) resetCapturedMouse();
        return true;
    }

    private void closeHost() {
        setCapture(false);
        if (channel != null) channel.setMethodCallHandler(null);
        if (importCancellation != null) importCancellation.set(true);
        pendingPicker = null;
        channel = null;
        // Unregister before joining, so a producer waiting for a surface
        // buffer can unwind even if the Flutter renderer is going away.
        releaseTexture();
        if (host != 0) nativeDestroy(host);
        host = 0;
        flutterEngine = null;
    }

    private Map<String, Object> captureState() {
        Map<String, Object> state = new HashMap<>();
        state.put("enabled", capturing);
        state.put("locked", pointerLocked);
        return state;
    }

    private void send(String method, Object value) {
        if (channel != null) channel.invokeMethod(method, value);
    }

    private String active() { return nativeCatalog(host)[0]; }

    private File systems() throws IOException {
        File root = new File(getFilesDir().getCanonicalFile(), "Systems");
        if (Files.exists(root.toPath(), LinkOption.NOFOLLOW_LINKS) &&
                !Files.isDirectory(root.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            throw new IOException("系统目录不安全。");
        }
        return root;
    }

    private Map<String, Object> state() throws Exception {
        long[] status = nativeStatus(host);
        String[] catalog = nativeCatalog(host);
        Display.Mode panel = getWindowManager().getDefaultDisplay().getMode();
        int w = panel.getPhysicalWidth(), h = panel.getPhysicalHeight();
        Map<String, Object> state = new HashMap<>();
        state.put("machines", SystemPackage.list(systems()));
        state.put("panel", Arrays.asList(Math.max(w, h), Math.min(w, h)));
        state.put("resolution", getPreferences(MODE_PRIVATE).getString("display", ""));
        if (cpuMode != null) state.put("cpuMode", cpuMode);
        state.put("active", catalog[0]);
        state.put("startupProgram", catalog[1]);
        state.put("programs", Arrays.asList(catalog).subList(2, catalog.length));
        state.put("texture", texture == null ? -1L : texture.id());
        state.put("screenPlane", false);
        state.put("supportsPointerLock", captureView != null);
        state.put("hostReservedKeys", true);
        state.put("compatibility", compatibility);
        state.put("touchAsMouse", false);
        state.put("ready", status[READY] != 0);
        state.put("paused", status[PAUSED] != 0);
        state.put("stopped", stopped);
        state.put("width", (int)status[WIDTH]);
        state.put("height", (int)status[HEIGHT]);
        state.put("halfWidth", status[HALF_WIDTH] != 0);
        state.put("window", "");
        state.put("volume", volume);
        if (BuildConfig.NEO98_PHYSICAL_TRIAL) {
            // Match the AVD's 1280 x 800 guest desktop. The actual display
            // and Flutter surface still use this tablet's native geometry.
            state.put("panel", Arrays.asList(2560, 1600));
            state.put("test", Arrays.asList("--test-start", "--test-50"));
        }
        return state;
    }

    // Accept only IDs returned by the validated package catalog. Check the
    // filesystem again before either mounting or deleting a machine.
    private File machine(Object requested) throws Exception {
        if (!(requested instanceof String id)) return null;
        File root = systems();
        boolean installed = SystemPackage.list(root).stream().anyMatch(item -> id.equals(item.get("id")));
        if (!installed || id.contains("/") || id.contains("\\") || id.equals(".") || id.equals("..")) return null;
        File folder = new File(root, id);
        if (!folder.getCanonicalFile().equals(folder) ||
                !Files.isDirectory(folder.toPath(), LinkOption.NOFOLLOW_LINKS) ||
                !Files.isDirectory(new File(folder, "C").toPath(), LinkOption.NOFOLLOW_LINKS)) return null;
        File journal = new File(folder, "C.registry");
        if (Files.exists(journal.toPath(), LinkOption.NOFOLLOW_LINKS) &&
                !Files.isRegularFile(journal.toPath(), LinkOption.NOFOLLOW_LINKS)) return null;
        return folder;
    }

    private void remove(Object requested, MethodChannel.Result result) throws Exception {
        if (importCancellation != null || pendingPicker != null) throw new IOException("正在导入系统。");
        File folder = machine(requested);
        if (folder == null || folder.getName().equals(active())) throw new IOException("无法移除当前系统。");
        // walkFileTree follows no links by default. Any link is removed as
        // an entry in this private machine directory without visiting its target.
        Files.walkFileTree(folder.toPath(), new SimpleFileVisitor<Path>() {
            @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attributes) throws IOException {
                Files.delete(file);
                return FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult postVisitDirectory(Path dir, IOException failure) throws IOException {
                if (failure != null) throw failure;
                Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
        result.success(state());
    }

    private void createTexture(int width, int height) {
        TextureRegistry.SurfaceProducer entry = flutterEngine.getRenderer()
                .createSurfaceProducer(TextureRegistry.SurfaceLifecycle.manual);
        texture = entry;
        surfaceAllowed = true;
        entry.setCallback(new TextureRegistry.SurfaceProducer.Callback() {
            @Override public void onSurfaceCleanup() {
                if (texture != entry) return;
                surfaceAllowed = false;
                surface = null;
                if (host != 0) nativeSetSurface(host, nativeStatus(host)[GENERATION], null, 0, 0);
            }

            @Override public void onSurfaceAvailable() {
                if (texture != entry) return;
                surfaceAllowed = true;
                supplySurface(entry.getWidth(), entry.getHeight());
            }
        });
        entry.setSize(width, height);
        surface = entry.getSurface();
    }

    private void supplySurface(int width, int height) {
        if (texture == null || !surfaceAllowed || host == 0) return;
        if (texture.getWidth() != width || texture.getHeight() != height) {
            texture.setSize(width, height);
            surface = null;
        }
        // SurfaceProducer owns its Surface. It may create a new consumer
        // when its requested dimensions change or its old surface is lost.
        try {
            if (surface == null || !surface.isValid()) surface = texture.getSurface();
            if (surface != null && surface.isValid())
                nativeSetSurface(host, nativeStatus(host)[GENERATION], surface, width, height);
        } catch (RuntimeException ignored) {
            // A producer can be temporarily unavailable. The Windows worker
            // retries without blocking the main thread or losing guest state.
            surface = null;
        }
    }

    private void releaseTexture() {
        TextureRegistry.SurfaceProducer entry = texture;
        texture = null;
        surface = null;
        surfaceAllowed = false;
        if (host != 0) nativeSetSurface(host, nativeStatus(host)[GENERATION], null, 0, 0);
        if (entry != null) {
            entry.setCallback(null);
            entry.release();
        }
    }

    private static int dimension(Object value) {
        if (!(value instanceof Integer || value instanceof Long)) return 0;
        long number = ((Number)value).longValue();
        return number >= 480 && number <= 4096 ? (int)number : 0;
    }

    private void start(Object arguments, MethodChannel.Result result) throws Exception {
        if (!(arguments instanceof Map<?, ?> args) || importCancellation != null || pendingPicker != null) {
            throw new IOException("切换系统前请先保存工作并重新打开 Neo98。");
        }
        File folder = machine(args.get("id"));
        if (folder == null) throw new IOException("找不到已安装的系统。");
        int width = dimension(args.get("width")), height = dimension(args.get("height"));
        if (width < 640 || height == 0) throw new IOException("分辨率无效。");
        String startup = args.get("program") instanceof String p ? p : "";
        List<String> ids = new ArrayList<>(), paths = new ArrayList<>();
        if (args.get("programs") instanceof Map<?, ?> programs) {
            for (Map.Entry<?, ?> entry : programs.entrySet()) {
                if (entry.getKey() instanceof String id && entry.getValue() instanceof String path) {
                    ids.add(id);
                    paths.add(path);
                }
            }
        }
        boolean created = texture == null;
        try {
            if (created) createTexture(width, height);
            nativeCompatibility(compatibility);
            int action = nativeStart(host, folder.getName(), new File(folder, "C").getAbsolutePath(),
                    width, height, startup, ids.toArray(new String[0]), paths.toArray(new String[0]), surface);
            if (action == BOOT_INVALID) throw new IOException("切换系统前请先保存工作并重新打开 Neo98。");
            if (action == BOOT_MISSING_PROGRAM) throw new IOException("这套系统中没有找到游戏或游戏数据。");
            if (action != BOOT_NEW && action != BOOT_RESUME) throw new IOException("无法创建 Windows 会话。");
            if (action == BOOT_NEW) {
                stopped = "";
                volume = new HashMap<>();
            }
        } catch (Exception e) {
            if (created) releaseTexture();
            throw e;
        }
        result.success(state());
    }

    // Called by the attached guest thread. The Flutter channel and shared
    // host state are owned by the main thread. A stopped generation cannot
    // deliver any delayed events to another boot or Activity.
    private void onGuestEvent(long generation, int event, int a, int b, boolean flag, byte[] message) {
        main.post(() -> {
            if (host == 0 || channel == null || nativeStatus(host)[GENERATION] != generation) return;
            switch (event) {
                case EVENT_SURFACE:
                    supplySurface(a, b);
                    break;
                case EVENT_FRAME:
                    if (texture != null) texture.scheduleFrame();
                    if (nativeFrame(host, generation, a, b, flag)) {
                        Map<String, Object> frame = new HashMap<>();
                        frame.put("width", a);
                        frame.put("height", b);
                        frame.put("window", "");
                        frame.put("halfWidth", flag);
                        send("frame", frame);
                    }
                    break;
                case EVENT_READY:
                    if (nativeReady(host, generation)) send("ready", null);
                    break;
                case EVENT_VOLUME:
                    volume = new HashMap<>();
                    volume.put("level", a);
                    volume.put("muted", flag);
                    send("volume", volume);
                    break;
                case EVENT_STOPPED:
                case EVENT_REBOOT:
                    if (!nativeEnd(host, generation)) return;
                    releaseTexture();
                    stopped = event == EVENT_REBOOT ? "正在重新启动 Windows" :
                            message == null || message.length == 0 ? "Windows 已关闭" :
                                    new String(message, StandardCharsets.UTF_8);
                    setCapture(false);
                    send(event == EVENT_REBOOT ? "reboot" : "stopped", stopped);
                    break;
                default: break;
            }
        });
    }

    private static void fail(MethodChannel.Result result, Exception error) {
        String message = error.getLocalizedMessage();
        result.error("neo98", message == null || message.isEmpty() ? "操作未能完成" : message, null);
    }

    private void handle(MethodCall call, MethodChannel.Result result) {
        handle(call, result, 40);
    }

    private void handle(MethodCall call, MethodChannel.Result result, int remaining) {
        try {
            // A rapid relaunch can create this Activity before the old one's
            // onDestroy. Yield the main looper so teardown can release the
            // single native bridge. Never queue input or steal a live guest.
            if (host == 0 && "state".equals(call.method)) {
                acquireHost();
                if (host == 0 && remaining > 0) {
                    MethodChannel owner = channel;
                    main.postDelayed(() -> {
                        if (channel == owner && owner != null && !isFinishing() && !isDestroyed())
                            handle(call, result, remaining - 1);
                    }, 50);
                    return;
                }
            }
            if (host == 0) throw new IOException("请先关闭另一个 Neo98 会话。");
            switch (call.method) {
                case "state": result.success(state()); break;
                case "compatibility": {
                    if (nativeStatus(host)[RUNNING] != 0 ||
                            !(call.arguments instanceof Integer flags) || flags < 0 || flags > 7) {
                        throw new IOException("请先关闭 Windows，再调整兼容性设置。");
                    }
                    compatibility = flags;
                    getPreferences(MODE_PRIVATE).edit().putInt("compatibility", flags).apply();
                    nativeCompatibility(flags);
                    result.success(state());
                    break;
                }
                case "cpuMode": {
                    if (cpuMode == null || cpuMode.equals("fallback") ||
                            !("auto".equals(call.arguments) || "reuse".equals(call.arguments))) {
                        throw new IOException("当前设备不支持切换执行引擎。");
                    }
                    boolean reuse = "reuse".equals(call.arguments);
                    String selected = nativeCpuMode(host, reuse);
                    if (selected == null) throw new IOException("请先关闭 Windows，再切换执行引擎。");
                    cpuMode = selected;
                    getPreferences(MODE_PRIVATE).edit().putBoolean("reuse", reuse).apply();
                    result.success(state());
                    break;
                }
                case "resolution":
                    if (nativeStatus(host)[RUNNING] == 0 && call.arguments instanceof String value && RESOLUTIONS.contains(value)) {
                        getPreferences(MODE_PRIVATE).edit().putString("display", value).apply();
                    }
                    result.success(null);
                    break;
                case "import": pickSystem(result); break;
                case "cancelImport":
                    if (importCancellation != null) importCancellation.set(true);
                    result.success(null);
                    break;
                case "remove": remove(call.arguments, result); break;
                case "start": start(call.arguments, result); break;
                case "pause":
                    boolean paused = !Boolean.FALSE.equals(call.arguments);
                    if (paused) setCapture(false);
                    nativePause(host, paused);
                    result.success(null);
                    break;
                case "capture":
                    setCapture(Boolean.TRUE.equals(call.arguments));
                    result.success(captureState());
                    break;
                case "releaseInput":
                    capturedKeyboard.clear();
                    resetCapturedMouse();
                    flutterButtons = 0;
                    nativeRelease(host);
                    result.success(null);
                    break;
                case "resize": case "hardware": case "arrow": case "scroll": case "touchScroll": case "pointer": case "trackpad": case "key":
                    if (call.arguments instanceof List<?> list && (list.size() == 2 || list.size() == 3)) {
                        long[] values = new long[list.size()];
                        boolean valid = true;
                        for (int i = 0; i < values.length; ++i) {
                            Object item = list.get(i);
                            if (!(item instanceof Integer || item instanceof Long)) { valid = false; break; }
                            values[i] = ((Number)item).longValue();
                        }
                        if (valid && values.length == 3 && values[2] >= 0 && values[2] <= 7 &&
                                (call.method.equals("pointer") || call.method.equals("trackpad"))) {
                            flutterButtons = (int)values[2];
                            values[2] |= capturedButtons;
                        }
                        if (valid && !(capturing && call.method.equals("hardware")))
                            nativeInput(host, call.method, values);
                    }
                    result.success(null);
                    break;
                case "program":
                    if (call.arguments instanceof String id) nativeProgram(host, id);
                    result.success(null);
                    break;
                case "text":
                    if (call.arguments instanceof String text) nativeText(host, text.getBytes(StandardCharsets.UTF_8));
                    result.success(null);
                    break;
                case "simulatorCalibration": result.success(null); break;
                default: result.notImplemented();
            }
        } catch (Exception error) { fail(result, error); }
    }

    private void pickSystem(MethodChannel.Result result) throws Exception {
        if (pendingPicker != null || importCancellation != null) throw new IOException("正在导入系统。");
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/zip", "application/x-zip-compressed", "application/octet-stream"});
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        pendingPicker = result;
        try { startActivityForResult(intent, PICK_SYSTEM); }
        catch (Exception e) { pendingPicker = null; throw e; }
    }

    @Override public void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_SYSTEM) return;
        MethodChannel.Result result = pendingPicker;
        pendingPicker = null;
        if (result == null) return;
        Uri source = resultCode == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (source == null) { result.success(null); return; }
        if (!"content".equals(source.getScheme())) {
            fail(result, new IOException("无法读取所选系统包。"));
            return;
        }
        AtomicBoolean cancelled = new AtomicBoolean(false);
        importCancellation = cancelled;
        send("progress", 0.0);
        libraryQueue.execute(() -> importSystem(source, cancelled, result));
    }

    private String packageName(Uri source) {
        String name = null;
        try (Cursor cursor = getContentResolver().query(source,
                new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) name = cursor.getString(0);
        } catch (RuntimeException ignored) { /* A provider may omit display metadata. */ }
        if (name == null || name.isEmpty() || name.startsWith(".") ||
                name.contains("/") || name.contains("\\") || name.contains("..") ||
                name.codePoints().anyMatch(Character::isISOControl) ||
                name.getBytes(StandardCharsets.UTF_8).length > 180) return "系统包.zip";
        if (!name.toLowerCase(Locale.ROOT).endsWith(".zip")) name += ".zip";
        return name;
    }

    private void importSystem(Uri source, AtomicBoolean cancelled, MethodChannel.Result result) {
        File directory = null, temporary = null;
        Exception failure = null;
        try {
            // A unique private directory keeps imports separate. Only a
            // validated simple filename is used to preserve the library title.
            directory = Files.createTempDirectory(getCacheDir().toPath(), "neo98-system-").toFile();
            temporary = new File(directory, packageName(source));
            Files.createFile(temporary.toPath());
            try (InputStream input = getContentResolver().openInputStream(source);
                    FileOutputStream output = new FileOutputStream(temporary)) {
                if (input == null) throw new IOException("无法读取所选系统包。");
                byte[] buffer = new byte[256 * 1024];
                int count;
                while (!cancelled.get() && (count = input.read(buffer)) != -1) {
                    if (count > 0) output.write(buffer, 0, count);
                }
            }
            if (cancelled.get()) throw new CancellationException();
            SystemPackage.install(temporary, systems(), cancelled, progress -> main.post(() -> {
                if (importCancellation == cancelled && !cancelled.get()) send("progress", progress);
            }));
        } catch (Exception error) { failure = error; }
        finally {
            try {
                if (temporary != null) Files.deleteIfExists(temporary.toPath());
                if (directory != null) Files.deleteIfExists(directory.toPath());
            } catch (IOException ignored) { /* Android may reclaim this private cache entry. */ }
        }
        final Exception error = failure;
        main.post(() -> {
            if (host == 0 || channel == null || importCancellation != cancelled) return;
            importCancellation = null;
            if (error != null && cancelled.get()) result.success(null);
            else if (error != null) fail(result, error);
            else {
                try { result.success(state()); }
                catch (Exception e) { fail(result, e); }
            }
        });
    }
}
