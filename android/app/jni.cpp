// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include <jni.h>

extern "C" JNIEXPORT jstring JNICALL
Java_org_pokopia_synthetic_MainActivity_runProof(JNIEnv* env, jclass) {
    std::string report;
    run_lifted_ipc(report);
    return env->NewStringUTF(report.c_str());
}
