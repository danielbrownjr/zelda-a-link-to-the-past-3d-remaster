#include <jni.h>
#include "src/assets.h"

JNIEXPORT jint JNICALL
Java_com_danielbrownjr_pockethyrule_AppStorage_validateAssets(JNIEnv *env, jclass type, jstring path) {
  (void)type;
  const char *filename = (*env)->GetStringUTFChars(env, path, NULL);
  if (!filename) return -1;
  const AssetStatus status = ZeldaValidateAssetFile(filename);
  (*env)->ReleaseStringUTFChars(env, path, filename);
  return status;
}
