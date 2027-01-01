#include <jni.h>
#include "src/qualification.h"

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_enable(JNIEnv *env, jclass type, jboolean active) {
  (void)env;
  (void)type;
  Qual_Enable(active == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_resetTimeline(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  Qual_ResetTimeline();
}

JNIEXPORT jlong JNICALL
Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_sessionMillis(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  return (jlong)Qual_SessionMillis();
}

JNIEXPORT jstring JNICALL
Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_poll(JNIEnv *env, jclass type, jboolean finish) {
  (void)type;
  char json[kQualJsonSize];
  if (!Qual_Poll(json, sizeof(json), finish == JNI_TRUE)) return NULL;
  return (*env)->NewStringUTF(env, json);
}
