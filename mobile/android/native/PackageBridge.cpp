// SPDX-License-Identifier: GPL-2.0-or-later
#include <jni.h>
#include "Package.h"
#include "Host.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>

namespace {
jbyteArray bytes(JNIEnv *env, const void *data, size_t count) {
    if (count > size_t(std::numeric_limits<jsize>::max()) || env->ExceptionCheck()) return nullptr;
    auto result = env->NewByteArray(jsize(count));
    if (result && count)
        env->SetByteArrayRegion(result, 0, jsize(count), static_cast<const jbyte *>(data));
    return result;
}

jbyteArray bytes(JNIEnv *env, const char *text) {
    return text ? bytes(env, text, std::strlen(text)) : nullptr;
}

bool string(JNIEnv *env, jbyteArray value, std::string &result) {
    if (!value || env->ExceptionCheck()) return false;
    result.resize(env->GetArrayLength(value));
    if (!result.empty())
        env->GetByteArrayRegion(value, 0, jsize(result.size()), reinterpret_cast<jbyte *>(result.data()));
    return !env->ExceptionCheck() && result.find('\0') == std::string::npos;
}

struct Frame {
    JNIEnv *env;
    bool valid;
    explicit Frame(JNIEnv *e) : env(e), valid(!e->ExceptionCheck() && e->PushLocalFrame(16) == 0) {}
    ~Frame() { if (valid) env->PopLocalFrame(nullptr); }
};

struct Adapter {
    JNIEnv *env;
    jobject object;
    jclass type;
    Adapter(JNIEnv *e, jobject o) : env(e), object(o), type(e->GetObjectClass(o)) {}
    jmethodID method(const char *name, const char *signature) const {
        return env->ExceptionCheck() ? nullptr : env->GetMethodID(type, name, signature);
    }
};

struct Import : Adapter {
    jmethodID cancel, progress, canonical, metadata, update, finish, parse, format,
              version, count, prepare, fail;

    Import(JNIEnv *e, jobject o) : Adapter(e, o),
        cancel(method("cancelled", "()Z")), progress(method("progress", "(D)V")),
        canonical(method("canonical", "([B)[B")), metadata(method("metadata", "([B)[B")),
        update(method("update", "([B)V")), finish(method("finish", "()[B")),
        parse(method("parse", "([BJ)V")), format(method("format", "()[B")),
        version(method("version", "()J")), count(method("count", "()I")),
        prepare(method("prepare", "([B[B)V")), fail(method("fail", "(I[B)V")) {}

    bool check(N98Package *package, int status) const {
        Frame frame(env);
        if (!frame.valid) return false;
        if (status == N98PackageOK) return true;
        auto detail = bytes(env, package ? n98_package_detail(package) : "");
        if (!env->ExceptionCheck()) env->CallVoidMethod(object, fail, jint(status), detail);
        return false;
    }
};

// The canonical_name callback has no context. The package contract runs all
// callbacks on the importing thread, so concurrent imports get separate adapters.
thread_local Import *activeImport = nullptr;

struct ActiveImport {
    Import *previous;
    explicit ActiveImport(Import *current) : previous(activeImport) { activeImport = current; }
    ~ActiveImport() { activeImport = previous; }
};

int cancelled(void *context) {
    auto &job = *static_cast<Import *>(context);
    return job.env->ExceptionCheck() || job.env->CallBooleanMethod(job.object, job.cancel);
}

void progress(void *context, double value) {
    auto &job = *static_cast<Import *>(context);
    if (!job.env->ExceptionCheck()) job.env->CallVoidMethod(job.object, job.progress, value);
}

char *canonicalName(const char *path) {
    auto &job = *activeImport;
    Frame frame(job.env);
    if (!frame.valid) return nullptr;
    auto name = bytes(job.env, path);
    if (job.env->ExceptionCheck()) return nullptr;
    auto normalized = static_cast<jbyteArray>(job.env->CallObjectMethod(job.object, job.canonical, name));
    std::string key;
    return string(job.env, normalized, key) ? strdup(key.c_str()) : nullptr;
}

int metadata(void *context, const char *path, int64_t *ns, int *readonly, char *digest) {
    auto &job = *static_cast<Import *>(context);
    Frame frame(job.env);
    if (!frame.valid) return 0;
    auto name = bytes(job.env, path);
    if (job.env->ExceptionCheck()) return 0;
    auto value = static_cast<jbyteArray>(job.env->CallObjectMethod(job.object, job.metadata, name));
    std::array<uint8_t, 73> encoded{};
    if (job.env->ExceptionCheck() || !value || job.env->GetArrayLength(value) != jsize(encoded.size())) return 0;
    job.env->GetByteArrayRegion(value, 0, encoded.size(), reinterpret_cast<jbyte *>(encoded.data()));
    if (job.env->ExceptionCheck()) return 0;
    uint64_t timestamp = 0;
    for (size_t i = 0; i < 8; ++i) timestamp = (timestamp << 8) | encoded[i];
    std::memcpy(ns, &timestamp, sizeof(timestamp));
    *readonly = encoded[8];
    std::memcpy(digest, encoded.data() + 9, 64);
    return 1;
}

void update(void *context, const uint8_t *data, size_t count) {
    auto &job = *static_cast<Import *>(context);
    Frame frame(job.env);
    if (!frame.valid) return;
    auto chunk = bytes(job.env, data, count);
    if (!job.env->ExceptionCheck()) job.env->CallVoidMethod(job.object, job.update, chunk);
}

void finish(void *context, uint8_t *digest) {
    auto &job = *static_cast<Import *>(context);
    Frame frame(job.env);
    if (!frame.valid) return;
    auto value = static_cast<jbyteArray>(job.env->CallObjectMethod(job.object, job.finish));
    if (!job.env->ExceptionCheck() && value && job.env->GetArrayLength(value) == 32)
        job.env->GetByteArrayRegion(value, 0, 32, reinterpret_cast<jbyte *>(digest));
}

struct Library : Adapter {
    jmethodID read, emit;
    Library(JNIEnv *e, jobject o) : Adapter(e, o),
        read(method("read", "([B[BZ)D")), emit(method("emit", "(I)V")) {}
};

double readMachine(void *context, const char *path, const char *id) {
    auto &library = *static_cast<Library *>(context);
    Frame frame(library.env);
    if (!frame.valid) return NAN;
    auto json = bytes(library.env, path);
    auto folder = bytes(library.env, id);
    if (library.env->ExceptionCheck()) return NAN;
    const auto drive = std::filesystem::path(path).parent_path() / "C";
    return library.env->CallDoubleMethod(library.object, library.read, json, folder,
                                         jboolean(n98_has_elemental_arts(drive.c_str())));
}

void emitMachine(void *context, size_t index) {
    auto &library = *static_cast<Library *>(context);
    if (!library.env->ExceptionCheck()) library.env->CallVoidMethod(library.object, library.emit, jint(index));
}

void ioException(JNIEnv *env, const char *message) {
    if (!env->ExceptionCheck()) {
        if (auto type = env->FindClass("java/io/IOException")) env->ThrowNew(type, message);
    }
}
} // namespace

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_SystemPackage_nativeInstall(JNIEnv *env, jclass, jbyteArray archive,
                                                 jbyteArray destination, jobject codecs) try {
    Import job(env, codecs);
    if (env->ExceptionCheck()) return;
    ActiveImport active(&job);
    N98PackageHooks hooks{&job, cancelled, progress, canonicalName, metadata, update, finish};
    std::unique_ptr<N98Package, decltype(&n98_package_close)> package(n98_package_create(&hooks), n98_package_close);
    if (!package) { job.check(nullptr, N98PackageDamaged); return; }
    std::string source, target;
    if (!string(env, archive, source) || !string(env, destination, target)) {
        job.check(package.get(), N98PackageUnsafe);
        return;
    }
    if (!job.check(package.get(), n98_package_scan(package.get(), source.c_str()))) return;
    size_t length = 0;
    auto manifest = n98_package_manifest(package.get(), &length);
    auto data = bytes(env, manifest, length);
    if (!env->ExceptionCheck())
        env->CallVoidMethod(job.object, job.parse, data, jlong(n98_package_bytes(package.get())));
    if (data) env->DeleteLocalRef(data);
    if (env->ExceptionCheck()) return;
    auto rawFormat = static_cast<jbyteArray>(env->CallObjectMethod(job.object, job.format));
    std::string format;
    if (!string(env, rawFormat, format)) {
        job.check(package.get(), N98PackageIncompatible);
        return;
    }
    env->DeleteLocalRef(rawFormat);
    auto version = env->CallLongMethod(job.object, job.version);
    if (env->ExceptionCheck()) return;
    auto entries = env->CallIntMethod(job.object, job.count);
    if (env->ExceptionCheck()) return;
    if (!job.check(package.get(), n98_package_extract(package.get(), format.c_str(), version,
                                                      size_t(entries), target.c_str()))) return;
    auto stage = bytes(env, n98_package_stage(package.get()));
    auto journal = bytes(env, n98_package_journal(package.get()));
    if (!env->ExceptionCheck()) env->CallVoidMethod(job.object, job.prepare, stage, journal);
    if (env->ExceptionCheck()) return;
    job.check(package.get(), n98_package_commit(package.get()));
} catch (...) {
    ioException(env, "Unable to import the system package.");
}

extern "C" JNIEXPORT void JNICALL
Java_org_neo98_mobile_SystemPackage_nativeList(JNIEnv *env, jclass, jbyteArray root, jobject receiver) try {
    Library library(env, receiver);
    std::string path;
    if (!env->ExceptionCheck() && string(env, root, path))
        n98_installed(path.c_str(), &library, readMachine, emitMachine);
} catch (...) {
    ioException(env, "Unable to list installed systems.");
}
