// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../core/Display.h"
#include "../../core/Host.h"
#include "../../core/Runtime.h"
#include "host_vulkan.h"
#ifdef NEO98_ANDROID_TRIAL
#include "tests/TabletTrial.h"
#include "tests/GraphicsTrial.h"
#endif
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <pthread.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>

#ifdef NEO98_ANDROID_FEX
namespace X86 { bool ConfigureAndroidFex(bool enabled); }
#endif

namespace {
// All Host operations belong to Android's main thread. The mounted drive
// outlives the Flutter Activity, just as it outlives a guest shutdown.
N98Host *processHost() {
    static const std::unique_ptr<N98Host, decltype(&n98_host_destroy)> host(
        n98_host_create(), n98_host_destroy);
    return host.get();
}

enum Event { Frame = 1, Ready, Volume, Stopped, Reboot, SurfaceRequired };
constexpr size_t workerStack = 16 * 1024 * 1024;

struct Worker {
    JavaVM *vm = nullptr;
    jobject activity;
    jmethodID callback;
    // The main thread owns the current producer target. Each presentation
    // takes an additional native reference, so replacement never waits for
    // the graphics consumer or releases the worker's in-flight buffer.
    std::mutex targetMutex;
    ANativeWindow *window;
    int targetWidth, targetHeight;
    std::atomic<uint64_t> targetVersion{1};
    uint64_t producerVersion = 1; // protected by targetMutex
    N98Session *session = n98_session_create(nullptr);
    const uint64_t generation;
    const std::string drive, program;
    const int width, height;
    std::atomic_bool stop{false};
    pthread_t thread{};
    bool started = false;

    Worker(JNIEnv *env, jobject target, ANativeWindow *surface, uint64_t gen,
           const char *path, const char *boot, int w, int h)
        : activity(env->NewGlobalRef(target)), window(surface), targetWidth(w), targetHeight(h), generation(gen),
          drive(path), program(boot), width(w), height(h) {
        env->GetJavaVM(&vm);
        jclass cls = env->GetObjectClass(target);
        callback = env->GetMethodID(cls, "onGuestEvent", "(JIIIZ[B)V");
        env->DeleteLocalRef(cls);
    }

    void replaceWindow(ANativeWindow *next, int w, int h) {
        ANativeWindow *old;
        {
            std::lock_guard<std::mutex> lock(targetMutex);
            old = window;
            // SurfaceRequired can supply the current Surface again. Only a
            // different producer may switch back from CPU locks to Vulkan.
            if (old != next || targetWidth != w || targetHeight != h) ++targetVersion;
            if (old != next) producerVersion = targetVersion.load();
            window = next;
            targetWidth = w;
            targetHeight = h;
        }
        if (old) ANativeWindow_release(old);
    }

    ANativeWindow *acquireWindow(int w, int h, uint64_t &version, uint64_t &producer) {
        std::lock_guard<std::mutex> lock(targetMutex);
        version = targetVersion.load();
        producer = producerVersion;
        if (!window || w != targetWidth || h != targetHeight) return nullptr;
        ANativeWindow_acquire(window);
        return window;
    }

    bool start() {
        if (!activity || !callback || !vm || !window) return false;
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) != 0) return false;
        const int stack = pthread_attr_setstacksize(&attr, workerStack);
        if (!stack) started = pthread_create(&thread, &attr, &entry, this) == 0;
        pthread_attr_destroy(&attr);
        return started;
    }

    void close(JNIEnv *env) {
        if (started) {
            stop.store(true);
            // A suspended session waits inside step. Wake it to let the
            // same guest thread unwind all handles and flush its registry.
            n98_session_pause(session, 0);
            pthread_join(thread, nullptr);
        }
        n98_session_destroy(session);
        if (window) ANativeWindow_release(window);
        if (activity) env->DeleteGlobalRef(activity);
    }

    static void *entry(void *context) {
        auto &worker = *static_cast<Worker *>(context);
        pthread_setname_np(pthread_self(), "Neo98.Windows");
        JNIEnv *env = nullptr;
        if (worker.vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
        worker.run(env);
        worker.vm->DetachCurrentThread();
        return nullptr;
    }

    void publish(JNIEnv *env, Event event, int a = 0, int b = 0,
                 bool flag = false, const char *message = nullptr) {
        if (stop.load()) return;
        jbyteArray bytes = nullptr;
        if (message) {
            const jsize length = std::strlen(message);
            bytes = env->NewByteArray(length);
            if (bytes) env->SetByteArrayRegion(bytes, 0, length,
                reinterpret_cast<const jbyte *>(message));
        }
        if (!env->ExceptionCheck())
            env->CallVoidMethod(activity, callback, jlong(generation), jint(event), jint(a),
                                jint(b), jboolean(flag), bytes);
        if (bytes) env->DeleteLocalRef(bytes);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            __android_log_print(ANDROID_LOG_ERROR, "Neo98", "Guest event delivery failed");
        }
    }

    void run(JNIEnv *env) {
        if (stop.load()) return;
#ifdef NEO98_ANDROID_TRIAL
        bool bootOnly = false;
        const auto mountedDrive = TabletTrial::scratchDrive(drive, bootOnly);
        if (mountedDrive.empty()) {
            publish(env, Stopped, 0, 0, false, "缺少独立的性能测试副本");
            return;
        }
        GraphicsTrial graphics;
        if (!graphics.configure(mountedDrive)) {
            publish(env, Stopped, 0, 0, false, "图形测试参数或 CPU 引擎不匹配");
            return;
        }
        const auto *launch = graphics.program(program.c_str());
        TabletTrial trial(session, bootOnly, graphics.active());
        auto &bootTrace = trial.bootTrace();
        bootTrace.beginStart();
#else
        const auto &mountedDrive = drive;
        const auto *launch = program.c_str();
#endif
        const int startResult = n98_session_start(session, mountedDrive.c_str(), launch, width, height);
#ifdef NEO98_ANDROID_TRIAL
        bootTrace.endStart();
        if (startResult != 1) graphics.fail("launch-failed");
#endif
        if (startResult != 1) {
            publish(env, Stopped, 0, 0, false, n98_session_error(session));
            return;
        }
        (void)neo98_enable_display();
        uint64_t configuredVersion = 0, presentedVersion = 0, activeProducer = 0;
        using Clock = std::chrono::steady_clock;
        Clock::time_point nextSurfaceRequest{};
        int requestedWidth = 0, requestedHeight = 0;
        int frameWidth = 0, frameHeight = 0;
        bool frameHalf = false;
        const auto notify = [&](Event event, int a = 0, int b = 0, bool flag = false) {
#ifdef NEO98_ANDROID_TRIAL
            auto notifyTimer = bootTrace.measureNotify();
#endif
            publish(env, event, a, b, flag);
        };
        while (!stop.load()) {
#ifdef NEO98_ANDROID_TRIAL
            auto stepTimer = bootTrace.measureStep();
#endif
            const auto step = n98_session_step(session, nullptr);
#ifdef NEO98_ANDROID_TRIAL
            stepTimer.finish();
#endif
            if (step.status != N98SessionRunning) {
#ifdef NEO98_ANDROID_TRIAL
                graphics.fail("session-ended");
#endif
                if (step.status == N98SessionReboot) publish(env, Reboot);
                else publish(env, Stopped, 0, 0, false, step.status == N98SessionStopped
                    ? "Windows 已关闭" : n98_session_error(session));
                return;
            }
#ifdef NEO98_ANDROID_TRIAL
            trial.step(step);
#endif
            if (step.shell) notify(Ready);
            if (step.volume >= 0) notify(Volume, step.volume, 0, step.muted != 0);
            // A replacement producer also needs the last complete desktop
            // when Windows has not changed its frame serial in the meantime.
            if (step.present || targetVersion.load() != presentedVersion) {
#ifdef NEO98_ANDROID_TRIAL
                auto displayTimer = bootTrace.measureDisplay();
#endif
                int w = 0, h = 0;
                int result = N98DisplayRetry;
                double syncSeconds = 0;
                if (!stop.load() && n98_frame_extent(&w, &h)) {
                    uint64_t version, producer;
                    std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> target(
                        acquireWindow(w, h, version, producer), ANativeWindow_release);
                    Clock::time_point submitStart{};
                    if (configuredVersion && configuredVersion != version) {
                        // All Vulkan operations belong to the Windows worker.
                        // Relinquish the old producer before changing geometry,
                        // even if Java has not supplied a replacement yet.
                        HostVulkan::InvalidateAndroid();
                        configuredVersion = 0;
                    }
                    if (target) {
                        if (configuredVersion != version &&
                            ANativeWindow_setBuffersGeometry(target.get(), w, h, WINDOW_FORMAT_RGBA_8888) == 0) {
                            configuredVersion = version;
                            if (activeProducer != producer) {
                                activeProducer = producer;
                                (void)neo98_enable_display();
                            }
                        }
                        if (configuredVersion == version && targetVersion.load() == version) {
                            submitStart = Clock::now();
                            result = neo98_present(target.get(), nullptr, nullptr);
                        }
                    }
                    const auto now = Clock::now();
                    if (!target || result == N98DisplayRetry) {
                        if (w != requestedWidth || h != requestedHeight || now >= nextSurfaceRequest) {
                            requestedWidth = w;
                            requestedHeight = h;
                            nextSurfaceRequest = now + std::chrono::milliseconds(500);
                            notify(SurfaceRequired, w, h);
                        }
                    }
                    // Ignore an in-flight frame if the renderer retired its
                    // target during the copy. The next turn retries the new one.
                    if (targetVersion.load() != version) result = N98DisplayRetry;
                    if (result == N98DisplayReady || result == N98DisplayCopied) {
                        presentedVersion = version;
                        syncSeconds = std::chrono::duration<double>(now - submitStart).count();
                        const bool half = step.present ? step.half_width != 0 : neo98_half_width() != 0;
                        if (w != frameWidth || h != frameHeight || half != frameHalf) {
                            frameWidth = w;
                            frameHeight = h;
                            frameHalf = half;
                            notify(Frame, w, h, half);
                        }
                    } else if (result == N98DisplayUnchanged) {
                        presentedVersion = version;
                    }
                }
                // No callback is passed to neo98_present. Complete each
                // session-requested turn once, including a surface handoff.
                if (step.present) {
                    n98_session_frame_done(session, !stop.load() &&
                        (result == N98DisplayRetry || result == N98DisplaySubmitted));
                    if (syncSeconds > 0) n98_session_sync_presented(session, syncSeconds);
                }
#ifdef NEO98_ANDROID_TRIAL
                bootTrace.frameResult(result == N98DisplayReady || result == N98DisplayCopied,
                                      result == N98DisplayRetry || result == N98DisplaySubmitted);
                trial.presented(result, syncSeconds);
                graphics.presented(result, w, h, syncSeconds);
#endif
            }
            if (!stop.load()) {
#ifdef NEO98_ANDROID_TRIAL
                auto idleTimer = bootTrace.measureIdle();
#endif
                n98_session_idle(session);
            }
        }
        n98_session_stop(session);
    }
};

struct Bridge {
    std::unique_ptr<Worker> worker;
    N98Host *host = processHost();

    bool current(uint64_t generation) const {
        const auto s = n98_host_state(host);
        return s.running && s.generation == generation;
    }
    void syncPause() {
        if (worker) n98_session_pause(worker->session, n98_host_suspended(host));
    }
    void end(JNIEnv *env) {
        if (worker) {
            n98_host_stop(host);
            worker->close(env);
            worker.reset();
        }
    }
};

Bridge *activeBridge = nullptr;
Bridge *bridge(jlong handle) { return reinterpret_cast<Bridge *>(handle); }

std::string utf8(JNIEnv *env, jstring value) {
    if (!value) return {};
    const char *bytes = env->GetStringUTFChars(value, nullptr);
    if (!bytes) return {};
    std::string result(bytes);
    env->ReleaseStringUTFChars(value, bytes);
    return result;
}
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_neo98_mobile_MainActivity_nativeCreate(JNIEnv *, jobject) {
    if (activeBridge) return 0;
    activeBridge = new Bridge;
    return reinterpret_cast<jlong>(activeBridge);
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeDestroy(JNIEnv *env, jobject, jlong handle) {
    auto *b = bridge(handle);
    if (!b || b != activeBridge) return;
    b->end(env);
    n98_host_foreground(b->host, false);
    delete b;
    activeBridge = nullptr;
}

extern "C" JNIEXPORT jlongArray JNICALL
Java_org_neo98_mobile_MainActivity_nativeStatus(JNIEnv *env, jobject, jlong handle) {
    const auto s = n98_host_state(bridge(handle)->host);
    const jlong values[] = {jlong(s.generation), s.running, s.ready, s.paused,
                           s.width, s.height, s.half_width};
    jlongArray array = env->NewLongArray(sizeof(values) / sizeof(values[0]));
    if (array) env->SetLongArrayRegion(array, 0, sizeof(values) / sizeof(values[0]), values);
    return array;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_neo98_mobile_MainActivity_nativeCpuMode(JNIEnv *env, jobject, jlong handle, jboolean reuse) {
#if defined(NEO98_ANDROID_FEX) && !defined(NEO98_ANDROID_TRIAL)
    auto *b = bridge(handle);
    if (!b || b != activeBridge || b->worker || n98_host_state(b->host).running) return nullptr;
    const bool available = X86::ConfigureAndroidFex(!reuse);
    return env->NewStringUTF(available ? (reuse ? "reuse" : "auto") : "fallback");
#else
    return nullptr;
#endif
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_neo98_mobile_MainActivity_nativeCatalog(JNIEnv *env, jobject, jlong handle) {
    auto *host = bridge(handle)->host;
    const auto count = n98_host_program_count(host);
    jclass cls = env->FindClass("java/lang/String");
    if (!cls) return nullptr;
    jobjectArray result = env->NewObjectArray(count + 2, cls, nullptr);
    env->DeleteLocalRef(cls);
    if (!result) return nullptr;
    auto put = [&](jsize i, const char *value) {
        jstring s = env->NewStringUTF(value);
        if (s) {
            env->SetObjectArrayElement(result, i, s);
            env->DeleteLocalRef(s);
        }
    };
    put(0, n98_host_active(host));
    put(1, n98_host_startup(host));
    for (size_t i = 0; i < count; ++i) put(i + 2, n98_host_program_id(host, i));
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_neo98_mobile_MainActivity_nativeStart(JNIEnv *env, jobject target, jlong handle,
        jstring id, jstring drive, jint width, jint height, jstring startup,
        jobjectArray ids, jobjectArray paths, jobject surface) {
    auto *b = bridge(handle);
    const auto key = utf8(env, id), path = utf8(env, drive), program = utf8(env, startup);
    const auto action = n98_host_start(b->host, key.c_str(), path.c_str(), width, height, program.c_str());
    if (action != N98BootNew) {
        if (action == N98BootResume) b->syncPause();
        return action;
    }
    if (ids && paths && env->GetArrayLength(ids) == env->GetArrayLength(paths)) {
        for (jsize i = 0; i < env->GetArrayLength(ids); ++i) {
            auto name = static_cast<jstring>(env->GetObjectArrayElement(ids, i));
            auto relative = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
            n98_host_add_program(b->host, utf8(env, name).c_str(), utf8(env, relative).c_str());
            env->DeleteLocalRef(name);
            env->DeleteLocalRef(relative);
        }
    }
    ANativeWindow *window = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    b->worker = std::make_unique<Worker>(env, target, window, n98_host_state(b->host).generation,
        path.c_str(), n98_host_boot_path(b->host), width, height);
    b->syncPause();
    if (!b->worker->start()) {
        b->end(env);
        return 4;
    }
    return action;
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeSetSurface(JNIEnv *env, jobject, jlong handle,
        jlong generation, jobject surface, jint width, jint height) {
    auto *b = bridge(handle);
    if (!b->current(generation) || !b->worker) return;
    ANativeWindow *window = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    b->worker->replaceWindow(window, width, height);
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeForeground(JNIEnv *, jobject, jlong handle, jboolean foreground) {
    auto *b = bridge(handle);
    n98_host_foreground(b->host, foreground);
    b->syncPause();
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativePause(JNIEnv *, jobject, jlong handle, jboolean paused) {
    auto *b = bridge(handle);
    n98_host_pause(b->host, paused);
    b->syncPause();
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeRelease(JNIEnv *, jobject, jlong handle) {
    auto *b = bridge(handle);
    if (b->worker) n98_session_release(b->worker->session);
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeCompatibility(JNIEnv *, jclass, jint flags) {
    n98_set_compatibility(uint32_t(flags));
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeInput(JNIEnv *env, jobject, jlong handle, jstring method,
        jlongArray values) {
    auto *b = bridge(handle);
    if (!b->worker || !values) return;
    const jsize count = env->GetArrayLength(values);
    if (count < 2 || count > 3) return;
    jlong raw[3]{};
    env->GetLongArrayRegion(values, 0, count, raw);
    const intptr_t args[] = {intptr_t(raw[0]), intptr_t(raw[1]), intptr_t(raw[2])};
    n98_host_input(b->host, b->worker->session, utf8(env, method).c_str(), args, count, false, false);
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeProgram(JNIEnv *env, jobject, jlong handle, jstring id) {
    auto *b = bridge(handle);
    if (!b->worker) return;
    if (const auto *path = n98_host_program_path(b->host, utf8(env, id).c_str()))
        n98_session_send(b->worker->session, N98SessionLaunch, 0, 0, 0, path);
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_MainActivity_nativeText(JNIEnv *env, jobject, jlong handle, jbyteArray text) {
    auto *b = bridge(handle);
    if (!b->worker || !text) return;
    auto *bytes = env->GetByteArrayElements(text, nullptr);
    if (!bytes) return;
    n98_session_text(b->worker->session, reinterpret_cast<const uint8_t *>(bytes), env->GetArrayLength(text));
    env->ReleaseByteArrayElements(text, bytes, JNI_ABORT);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_neo98_mobile_MainActivity_nativeFrame(JNIEnv *, jobject, jlong handle, jlong generation,
        jint width, jint height, jboolean half) {
    auto *b = bridge(handle);
    return b->current(generation) && n98_host_frame(b->host, width, height, half, nullptr);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_neo98_mobile_MainActivity_nativeReady(JNIEnv *, jobject, jlong handle, jlong generation) {
    auto *b = bridge(handle);
    if (!b->current(generation)) return false;
    n98_host_ready(b->host);
    return true;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_neo98_mobile_MainActivity_nativeEnd(JNIEnv *env, jobject, jlong handle, jlong generation) {
    auto *b = bridge(handle);
    if (!b->current(generation)) return false;
    b->end(env);
    return true;
}
