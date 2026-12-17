// JNI bridge between GameView.java and the C++ engine (game.h/game.cpp).
// Deliberately thin: every method forwards to the singleton Game.
//
// The plain-C pp_* exports at the bottom exist for the headless ctypes
// test (tools/headless_test.py), which drives this exact shared library
// without a device UI. They are harmless in the shipped app.

#include <jni.h>

#include "game.h"

namespace {

pixelpeak::Game &game() {
    static pixelpeak::Game instance;
    return instance;
}

void loadAtlas(JNIEnv *env, jintArray pixels, int w, int h, int which) {
    if (pixels == nullptr || w <= 0 || h <= 0) return;
    jint len = env->GetArrayLength(pixels);
    if (len <= 0) return;
    jint *data = env->GetIntArrayElements(pixels, nullptr);
    if (data == nullptr) return;
    if (w * h <= len) {
        auto *px = reinterpret_cast<uint32_t *>(data);
        if (which == 0) game().loadTiles(px, w, h);
        if (which == 1) game().loadChars(px, w, h);
        if (which == 2) game().loadBg(px, w, h);
    }
    env->ReleaseIntArrayElements(pixels, data, JNI_ABORT);
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeReset(JNIEnv *, jobject) {
    game().reset();
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeUpdate(JNIEnv *, jobject, jfloat dt) {
    game().update(dt);
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeRender(JNIEnv *env, jobject, jintArray pixels,
                                                 jint width, jint height) {
    if (pixels == nullptr) return;
    if (env->GetArrayLength(pixels) < width * height) return;
    jint *data = env->GetIntArrayElements(pixels, nullptr);
    if (data != nullptr) {
        game().render(reinterpret_cast<uint32_t *>(data), width, height);
        env->ReleaseIntArrayElements(pixels, data, JNI_COMMIT);
    }
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeSetRenderSize(JNIEnv *, jobject,
                                                        jint w, jint h) {
    game().setRenderSize(w, h);
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeButtons(JNIEnv *, jobject, jint mask) {
    game().setButtons(mask);
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeTap(JNIEnv *, jobject) {
    game().tap();
}

JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeLoadTiles(JNIEnv *env, jobject, jintArray px, jint w, jint h) {
    loadAtlas(env, px, w, h, 0);
}
JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeLoadChars(JNIEnv *env, jobject, jintArray px, jint w, jint h) {
    loadAtlas(env, px, w, h, 1);
}
JNIEXPORT void JNICALL
Java_com_example_pixelpeak_GameView_nativeLoadBg(JNIEnv *env, jobject, jintArray px, jint w, jint h) {
    loadAtlas(env, px, w, h, 2);
}

JNIEXPORT jint JNICALL
Java_com_example_pixelpeak_GameView_nativeScore(JNIEnv *, jobject) {
    return game().score();
}

JNIEXPORT jint JNICALL
Java_com_example_pixelpeak_GameView_nativeCoins(JNIEnv *, jobject) {
    return game().coins();
}

JNIEXPORT jint JNICALL
Java_com_example_pixelpeak_GameView_nativeLives(JNIEnv *, jobject) {
    return game().lives();
}

JNIEXPORT jint JNICALL
Java_com_example_pixelpeak_GameView_nativeState(JNIEnv *, jobject) {
    return static_cast<jint>(game().state());
}

JNIEXPORT jint JNICALL
Java_com_example_pixelpeak_GameView_nativePollSound(JNIEnv *, jobject) {
    return game().pollSoundEvent();
}

// ---- headless test API (ctypes) -------------------------------------------

JNIEXPORT void *JNICALL pp_new() {
    return new pixelpeak::Game();
}
JNIEXPORT void JNICALL pp_load_tiles(void *g, const uint32_t *px, int w, int h) {
    static_cast<pixelpeak::Game *>(g)->loadTiles(px, w, h);
}
JNIEXPORT void JNICALL pp_load_chars(void *g, const uint32_t *px, int w, int h) {
    static_cast<pixelpeak::Game *>(g)->loadChars(px, w, h);
}
JNIEXPORT void JNICALL pp_load_bg(void *g, const uint32_t *px, int w, int h) {
    static_cast<pixelpeak::Game *>(g)->loadBg(px, w, h);
}
JNIEXPORT void JNICALL pp_buttons(void *g, int mask) {
    static_cast<pixelpeak::Game *>(g)->setButtons(mask);
}
JNIEXPORT void JNICALL pp_tap(void *g) {
    static_cast<pixelpeak::Game *>(g)->tap();
}
JNIEXPORT void JNICALL pp_update(void *g, float dt) {
    static_cast<pixelpeak::Game *>(g)->update(dt);
}
JNIEXPORT void JNICALL pp_render(void *g, uint32_t *px, int w, int h) {
    static_cast<pixelpeak::Game *>(g)->render(px, w, h);
}
JNIEXPORT int JNICALL pp_state(void *g) {
    return static_cast<int>(static_cast<pixelpeak::Game *>(g)->state());
}
JNIEXPORT int JNICALL pp_score(void *g) {
    return static_cast<pixelpeak::Game *>(g)->score();
}
JNIEXPORT int JNICALL pp_coins(void *g) {
    return static_cast<pixelpeak::Game *>(g)->coins();
}
JNIEXPORT int JNICALL pp_lives(void *g) {
    return static_cast<pixelpeak::Game *>(g)->lives();
}
JNIEXPORT int JNICALL pp_sound(void *g) {
    return static_cast<pixelpeak::Game *>(g)->pollSoundEvent();
}
JNIEXPORT void JNICALL pp_teleport(void *g, float x, float y) {
    static_cast<pixelpeak::Game *>(g)->debugTeleport(x, y);
}
JNIEXPORT void JNICALL pp_player(void *g, float *out) {
    auto *gm = static_cast<pixelpeak::Game *>(g);
    out[0] = gm->playerX();
    out[1] = gm->playerY();
    out[2] = gm->playerGrounded() ? 1.0f : 0.0f;
    out[3] = gm->cameraX();
}

}  // extern "C"
