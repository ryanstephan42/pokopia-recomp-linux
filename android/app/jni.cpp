// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include "nxrt/log.h"
#include <android/log.h>
#include <jni.h>

namespace {
void android_log(nxrt::LogLevel level, const char* text, void*) {
    __android_log_write(level == nxrt::LogLevel::Error ? ANDROID_LOG_ERROR :
                        level == nxrt::LogLevel::Warn ? ANDROID_LOG_WARN : ANDROID_LOG_INFO,
                        "PokopiaSynthetic", text);
}
}
extern "C" JNIEXPORT jstring JNICALL
Java_org_pokopia_synthetic_MainActivity_runProof(JNIEnv* env, jclass) {
    nxrt::log_set_sink(android_log, nullptr);
    std::string report;
    run_lifted_ipc(report);
    nxrt::log_set_sink(nullptr, nullptr);
    return env->NewStringUTF(report.c_str());
}
