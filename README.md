# Pixel Peak

A landscape 2D platformer for Android, written in **C++17** (the game
engine, physics and textured renderer) with a thin Java shell
(window, multi-touch buttons, HUD text, audio). Built and signed on
this phone — no PC, no Gradle.

- Virtual resolution 960x540, tile size 36px (18px atlas tiles x2).
- Textures: Kenney "Pixel Platformer" CC0 tile atlas (see
  [ATTRIBUTION.md](ATTRIBUTION.md)).
- Menu music: "Pixelland" by Kevin MacLeod (CC BY 3.0), loops in the
  main menu and pauses when the run starts.
- Run/jump with coyote time + jump buffering, one-way plank/leaf/red
  platforms, walkers, 2-HP robots and bats you can stomp, coins,
  gems, hearts, a checkpoint flag, pits, and a door at the far end
  of a 180-tile level.

## Build the APK

```sh
sh build.sh          # needs: clang++, aapt2, javac, d8, apksigner, android.jar
# -> build/com.example.pixelpeak.apk  (debug-signed)
```

## Headless engine test

`tools/headless_test.py` loads the *built* `libpixelpeak.so` through
ctypes (the `pp_*` exports in `cpp/jni.cpp`), feeds it the real atlas
pixels, scripts button inputs, asserts gameplay outcomes (movement,
jumping, coin pickup) and renders framebuffer PNGs you can look at:

```sh
python3 tools/headless_test.py build/native/lib/arm64-v8a/libpixelpeak.so
```

## Layout

| Path | What |
| --- | --- |
| `cpp/game.h`, `cpp/game.cpp` | Engine + level + software textured renderer (no Android deps) |
| `cpp/jni.cpp` | JNI bridge + headless-test exports |
| `src/com/example/pixelpeak/` | `MainActivity`, `GameView` (shell, HUD, buttons, music/SFX) |
| `assets/` | `tiles.png`, `chars.png`, `bg.png` atlas PNGs |
| `res/raw/menu_music.mp3` | Menu music loop |
| `res/raw/*.wav` | Synthesized SFX (`tools/make_sounds.py`) |
| `assets_src/` | Original downloaded zip + MP3 (provenance) |
