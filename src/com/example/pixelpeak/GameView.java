package com.example.pixelpeak;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.media.SoundPool;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.Map;

/**
 * Thin Android shell around the C++ engine (libpixelpeak.so).
 *
 * The render thread steps the native simulation, lets C++ draw the
 * textured world directly into an int[] framebuffer sized to the
 * surface, then blits it full-screen to the canvas. HUD text and the
 * touch buttons are drawn with Canvas in actual screen pixels, so the
 * game fills the phone's display at whatever resolution it has.
 *
 * Multi-touch is tracked per pointer and forwarded to C++ as a button
 * bitmask (left/right/jump), so the player can run and jump at the same time.
 *
 * Audio: menu music ("Pixelland" by Kevin MacLeod, CC BY 3.0) loops
 * while the engine is in the menu state and pauses during play.
 * Short sound effects are synthesized WAVs played through SoundPool.
 */
public class GameView extends SurfaceView implements SurfaceHolder.Callback {

    static {
        System.loadLibrary("pixelpeak");
    }

    // Must match enum pixelpeak::State in cpp/game.h.
    private static final int STATE_MENU = 0;
    private static final int STATE_PLAYING = 1;
    private static final int STATE_GAME_OVER = 2;
    private static final int STATE_WIN = 3;

    // Must match enum pixelpeak::SoundEvent in cpp/game.h.
    private static final int EVENT_JUMP = 0;
    private static final int EVENT_COIN = 1;
    private static final int EVENT_STOMP = 2;
    private static final int EVENT_HURT = 3;
    private static final int EVENT_START = 4;
    private static final int EVENT_CHECKPOINT = 5;
    private static final int EVENT_WIN = 6;
    private static final int EVENT_GAME_OVER = 7;
    private static final int EVENT_HEART = 8;
    private static final int EVENT_GEM = 9;

    // Must match kBtn* in cpp/game.h.
    private static final int BTN_LEFT = 1;
    private static final int BTN_RIGHT = 2;
    private static final int BTN_JUMP = 4;

    // Button layout as fractions of screen size (set once surface size is known).
    private float leftCx, leftCy, leftR;
    private float rightCx, rightCy, rightR;
    private float jumpCx, jumpCy, jumpR;

    // Implemented in cpp/jni.cpp -> lib/arm64-v8a/libpixelpeak.so
    private native void nativeReset();
    private native void nativeUpdate(float dtSeconds);
    private native void nativeRender(int[] pixels, int width, int height);
    private native void nativeButtons(int mask);
    private native void nativeTap();
    private native void nativeLoadTiles(int[] pixels, int w, int h);
    private native void nativeLoadChars(int[] pixels, int w, int h);
    private native void nativeLoadBg(int[] pixels, int w, int h);
    private native void nativeSetRenderSize(int w, int h);
    private native int nativeScore();
    private native int nativeCoins();
    private native int nativeLives();
    private native int nativeState();
    private native int nativePollSound();

    // Current surface size in pixels (0 until surfaceChanged fires).
    private int surfaceW = 960, surfaceH = 540;
    private int[] pixels;
    private Bitmap bitmap;
    private final Paint hudPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint buttonPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private final SharedPreferences prefs;
    private int highScore;
    private boolean newHighScore;

    // Sound effects (synthesized WAVs in res/raw).
    private volatile SoundPool soundPool;
    private int[] eventSounds;

    // Looping menu music (res/raw/menu_music.mp3), managed from the
    // render thread based on the engine state.
    private MediaPlayer menuMusic;

    private Thread thread;
    private volatile boolean running;
    private volatile int currentState = STATE_MENU;
    private volatile int currentMask = 0;
    private int lastState = -1;

    private final Map<Integer, Integer> pointerButtons = new HashMap<>();

    public GameView(Context context) {
        super(context);
        getHolder().addCallback(this);
        setFocusableInTouchMode(true);
        prefs = context.getSharedPreferences("pixelpeak", Context.MODE_PRIVATE);
        highScore = prefs.getInt("highScore", 0);
        hudPaint.setFakeBoldText(true);
        hudPaint.setTextAlign(Paint.Align.CENTER);

        loadAtlases(context);
        initSounds(context);
        initMusic(context);
        nativeReset();
    }

    /** Loads the three Kenney atlas PNGs from assets/ into the engine. */
    private void loadAtlases(Context context) {
        loadAtlas(context, "tiles.png", 0);
        loadAtlas(context, "chars.png", 1);
        loadAtlas(context, "bg.png", 2);
    }

    private void loadAtlas(Context context, String name, int which) {
        InputStream in = null;
        try {
            in = context.getAssets().open(name);
            Bitmap bmp = BitmapFactory.decodeStream(in);
            if (bmp == null) return;
            int w = bmp.getWidth();
            int h = bmp.getHeight();
            int[] px = new int[w * h];
            bmp.getPixels(px, 0, w, 0, 0, w, h);
            if (which == 0) nativeLoadTiles(px, w, h);
            else if (which == 1) nativeLoadChars(px, w, h);
            else nativeLoadBg(px, w, h);
            bmp.recycle();
        } catch (IOException ignored) {
            // Engine falls back to plain colored blocks without textures.
        } finally {
            if (in != null) {
                try { in.close(); } catch (IOException ignored) { }
            }
        }
    }

    private void initSounds(Context context) {
        soundPool = new SoundPool.Builder()
                .setMaxStreams(8)
                .setAudioAttributes(new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                        .build())
                .build();
        eventSounds = new int[10];
        eventSounds[EVENT_JUMP] = soundPool.load(context, R.raw.jump, 1);
        eventSounds[EVENT_COIN] = soundPool.load(context, R.raw.coin, 1);
        eventSounds[EVENT_STOMP] = soundPool.load(context, R.raw.stomp, 1);
        eventSounds[EVENT_HURT] = soundPool.load(context, R.raw.hurt, 1);
        eventSounds[EVENT_START] = soundPool.load(context, R.raw.start, 1);
        eventSounds[EVENT_CHECKPOINT] = soundPool.load(context, R.raw.checkpoint, 1);
        eventSounds[EVENT_WIN] = soundPool.load(context, R.raw.win, 1);
        eventSounds[EVENT_GAME_OVER] = soundPool.load(context, R.raw.gameover, 1);
        eventSounds[EVENT_HEART] = soundPool.load(context, R.raw.heart, 1);
        eventSounds[EVENT_GEM] = soundPool.load(context, R.raw.gem, 1);
    }

    private void initMusic(Context context) {
        try {
            menuMusic = MediaPlayer.create(context, R.raw.menu_music);
            if (menuMusic != null) {
                menuMusic.setLooping(true);
                menuMusic.setVolume(0.5f, 0.5f);
            }
        } catch (Exception ignored) {
            menuMusic = null;
        }
    }

    /** Starts/pauses the menu music to match the engine state. */
    private void syncMusic(int state) {
        MediaPlayer mp = menuMusic;
        if (mp == null) return;
        try {
            if (state == STATE_MENU) {
                if (!mp.isPlaying()) mp.start();
            } else if (mp.isPlaying()) {
                mp.pause();
            }
        } catch (Exception ignored) {
        }
    }

    public void pauseMusic() {
        MediaPlayer mp = menuMusic;
        if (mp != null) {
            try {
                if (mp.isPlaying()) mp.pause();
            } catch (Exception ignored) {
            }
        }
    }

    private void playSoundEvent(int event) {
        SoundPool sp = soundPool;
        if (sp == null || event < 0 || event >= eventSounds.length) return;
        int id = eventSounds[event];
        if (id != 0) sp.play(id, 0.7f, 0.7f, 1, 0, 1.0f);
    }

    /** (Re)creates the render buffer to match the surface size. */
    private void setSurfaceSize(int w, int h) {
        if (w <= 0 || h <= 0) return;
        surfaceW = w;
        surfaceH = h;
        pixels = new int[w * h];
        bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        nativeSetRenderSize(w, h);

        // Recompute touch-button layout for the new size.
        float r = Math.min(w, h) * 0.062f;
        leftCx = w * 0.09f;   leftCy = h * 0.865f; leftR = r;
        rightCx = w * 0.215f; rightCy = h * 0.865f; rightR = r;
        jumpCx = w * 0.905f;  jumpCy = h * 0.85f;  jumpR = r * 1.05f;
    }

    private void updateButtonLayout() {
        if (surfaceW > 0 && surfaceH > 0) setSurfaceSize(surfaceW, surfaceH);
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {
        running = true;
        thread = new Thread(new Runnable() {
            @Override public void run() { runLoop(); }
        }, "pixelpeak-render");
        thread.setDaemon(true);
        thread.start();
    }

    @Override public void surfaceChanged(SurfaceHolder holder, int format,
                                         int width, int height) {
        setSurfaceSize(width, height);
    }

    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        running = false;
        pauseMusic();
    }

    @Override protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        MediaPlayer mp = menuMusic;
        if (mp != null) {
            try { mp.release(); } catch (Exception ignored) { }
            menuMusic = null;
        }
        SoundPool sp = soundPool;
        if (sp != null) sp.release();
    }

    private void runLoop() {
        long last = SystemClock.elapsedRealtimeNanos();
        while (running) {
            long now = SystemClock.elapsedRealtimeNanos();
            float dt = (now - last) / 1_000_000_000f;
            last = now;
            if (dt > 0.05f) dt = 0.05f;
            if (dt < 0) dt = 0;

            nativeUpdate(dt);
            for (int i = 0; i < 6; i++) {
                int ev = nativePollSound();
                if (ev < 0) break;
                playSoundEvent(ev);
            }

            int state = nativeState();
            currentState = state;
            int score = nativeScore();
            int coins = nativeCoins();
            int lives = nativeLives();
            syncMusic(state);

            if ((state == STATE_GAME_OVER || state == STATE_WIN)
                    && lastState != state && score > highScore) {
                highScore = score;
                newHighScore = true;
                prefs.edit().putInt("highScore", highScore).apply();
            }
            if (state == STATE_PLAYING) newHighScore = false;
            lastState = state;

            // Wait until we have a real surface size before rendering.
            if (surfaceW <= 0 || surfaceH <= 0 || pixels == null) continue;

            nativeRender(pixels, surfaceW, surfaceH);
            bitmap.setPixels(pixels, 0, surfaceW, 0, 0, surfaceW, surfaceH);

            Canvas canvas = null;
            try {
                canvas = getHolder().lockCanvas();
                if (canvas == null) continue;
                canvas.drawColor(Color.BLACK);
                // Blit the engine frame full-screen (no letterboxing).
                canvas.drawBitmap(bitmap, 0, 0, null);
                drawFrame(canvas, state, score, coins, lives);
            } catch (Exception e) {
                if (!running) break;
            } finally {
                if (canvas != null) {
                    try {
                        getHolder().unlockCanvasAndPost(canvas);
                    } catch (Exception ignored) {
                    }
                }
            }
        }
    }

    /** Draws HUD text and touch buttons in actual screen pixels. */
    private void drawFrame(Canvas canvas, int state, int score, int coins, int lives) {
        if (state == STATE_PLAYING || state == STATE_GAME_OVER || state == STATE_WIN) {
            drawHud(canvas, state, score, coins, lives);
        }
        if (state == STATE_MENU) drawMenu(canvas);
        if (state == STATE_PLAYING) drawButtons(canvas);
        if (state == STATE_GAME_OVER) drawEndPanel(canvas, score, false);
        if (state == STATE_WIN) drawEndPanel(canvas, score, true);
    }

    // UI scale relative to a 540px-tall reference, so text stays readable
    // on anything from small phones to tablets.
    private float uiScale() {
        return surfaceH / 540.0f;
    }

    private void drawTextShadowed(Canvas canvas, String text, float x, float y,
                                  float size, int color) {
        float s = uiScale();
        hudPaint.setTextSize(size * s);
        hudPaint.setColor(Color.rgb(24, 48, 38));
        hudPaint.setAlpha(220);
        canvas.drawText(text, x + 3 * s, y + 3 * s, hudPaint);
        hudPaint.setColor(color);
        hudPaint.setAlpha(255);
        canvas.drawText(text, x, y, hudPaint);
    }

    private void drawHud(Canvas canvas, int state, int score, int coins, int lives) {
        float s = uiScale();
        float pad = 26 * s;
        hudPaint.setTextAlign(Paint.Align.LEFT);
        drawTextShadowed(canvas, "SCORE " + score, pad, pad * 1.7f, 34, Color.WHITE);

        // Coin icon + counter.
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(255, 196, 40));
        buttonPaint.setAlpha(255);
        float cx = pad, cy = pad * 2.9f, r = 11 * s;
        canvas.drawCircle(cx, cy, r, buttonPaint);
        buttonPaint.setColor(Color.rgb(214, 144, 20));
        canvas.drawCircle(cx, cy, r * 0.55f, buttonPaint);
        hudPaint.setTextAlign(Paint.Align.LEFT);
        drawTextShadowed(canvas, "x " + coins, pad + r * 2.2f, cy + r * 0.45f, 30, Color.WHITE);
        hudPaint.setTextAlign(Paint.Align.CENTER);

        // Lives as little hearts, top right.
        for (int i = 0; i < Math.max(0, lives); i++) {
            drawHeart(canvas, surfaceW - pad - i * 42 * s, pad * 1.7f, 15 * s,
                    Color.rgb(255, 92, 120));
        }

        if (state == STATE_PLAYING) {
            hudPaint.setAlpha(200);
            drawTextShadowed(canvas, "LEFT / RIGHT TO RUN - JUMP TO HOP, STOMP BADDIES",
                    surfaceW / 2f, surfaceH - pad * 0.8f, 19, Color.WHITE);
            hudPaint.setAlpha(255);
        }
    }

    private void drawHeart(Canvas canvas, float cx, float cy, float s, int color) {
        Path p = new Path();
        p.moveTo(cx, cy + s * 0.85f);
        p.cubicTo(cx - s * 1.5f, cy - s * 0.1f, cx - s * 0.65f, cy - s * 1.15f,
                cx, cy - s * 0.35f);
        p.cubicTo(cx + s * 0.65f, cy - s * 1.15f, cx + s * 1.5f, cy - s * 0.1f,
                cx, cy + s * 0.85f);
        p.close();
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(color);
        buttonPaint.setAlpha(255);
        canvas.drawPath(p, buttonPaint);
    }

    private void drawMenu(Canvas canvas) {
        float s = uiScale();
        float pad = 30 * s;
        float cx = surfaceW / 2f;

        // Soft dark panel behind the title for legibility.
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(20, 40, 34));
        buttonPaint.setAlpha(110);
        canvas.drawRoundRect(cx - 300 * s, pad * 1.2f, cx + 300 * s, pad * 4.6f, 26 * s, 26 * s, buttonPaint);
        buttonPaint.setAlpha(255);

        drawTextShadowed(canvas, "PIXEL PEAK", cx, pad * 2.6f, 86, Color.rgb(126, 255, 170));
        drawTextShadowed(canvas, "A  TINY  MEADOW  ADVENTURE", cx, pad * 3.9f, 28,
                Color.rgb(255, 220, 120));

        float pulse = 0.6f + 0.4f * (float) Math.sin(System.currentTimeMillis() / 300.0);
        hudPaint.setAlpha((int) (255 * pulse));
        hudPaint.setTextSize(42 * s);
        hudPaint.setColor(Color.WHITE);
        canvas.drawText("TAP TO START", cx, pad * 6.6f, hudPaint);
        hudPaint.setAlpha(255);

        if (highScore > 0) {
            drawTextShadowed(canvas, "BEST " + highScore, cx, pad * 7.6f, 26,
                    Color.rgb(255, 220, 120));
        }
        Paint credit = new Paint(Paint.ANTI_ALIAS_FLAG);
        credit.setTextAlign(Paint.Align.CENTER);
        credit.setTextSize(19 * s);
        credit.setColor(Color.rgb(28, 58, 46));
        credit.setAlpha(230);
        canvas.drawText("Tiles: Kenney Pixel Platformer (CC0)   Music: Pixelland "
                        + "by Kevin MacLeod (CC BY 3.0)",
                cx + 2 * s, surfaceH - pad * 0.5f, credit);
        credit.setColor(Color.WHITE);
        canvas.drawText("Tiles: Kenney Pixel Platformer (CC0)   Music: Pixelland "
                        + "by Kevin MacLeod (CC BY 3.0)",
                cx, surfaceH - pad * 0.5f - 2 * s, credit);
    }

    private void drawEndPanel(Canvas canvas, int score, boolean won) {
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(16, 28, 24));
        buttonPaint.setAlpha(165);
        canvas.drawRect(0, 0, surfaceW, surfaceH, buttonPaint);
        buttonPaint.setAlpha(255);

        float s = uiScale();
        float cx = surfaceW / 2f;

        drawTextShadowed(canvas, won ? "YOU DID IT!" : "GAME OVER",
                cx, surfaceH * 0.38f, 78,
                won ? Color.rgb(255, 220, 120) : Color.rgb(255, 140, 140));
        drawTextShadowed(canvas, "SCORE " + score, cx, surfaceH * 0.50f, 42,
                Color.WHITE);
        if (newHighScore) {
            drawTextShadowed(canvas, "NEW BEST!", cx, surfaceH * 0.60f, 32,
                    Color.rgb(126, 255, 170));
        } else if (highScore > 0) {
            drawTextShadowed(canvas, "BEST " + highScore, cx, surfaceH * 0.60f,
                    32, Color.rgb(255, 220, 120));
        }
        float pulse = 0.6f + 0.4f * (float) Math.sin(System.currentTimeMillis() / 300.0);
        hudPaint.setAlpha((int) (255 * pulse));
        hudPaint.setTextSize(36 * s);
        hudPaint.setColor(Color.WHITE);
        canvas.drawText(won ? "TAP FOR MENU" : "TAP TO TRY AGAIN",
                cx, surfaceH * 0.72f, hudPaint);
        hudPaint.setAlpha(255);
    }

    private void drawButtons(Canvas canvas) {
        int mask = currentMask;

        // Left / right arrows.
        drawArrowButton(canvas, leftCx, leftCy, leftR, -1, (mask & BTN_LEFT) != 0);
        drawArrowButton(canvas, rightCx, rightCy, rightR, 1, (mask & BTN_RIGHT) != 0);

        // Jump button (orange).
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(255, 140, 60));
        buttonPaint.setAlpha((mask & BTN_JUMP) != 0 ? 255 : 215);
        float r = jumpR * ((mask & BTN_JUMP) != 0 ? 0.92f : 1.0f);
        canvas.drawCircle(jumpCx, jumpCy, r, buttonPaint);
        buttonPaint.setStyle(Paint.Style.STROKE);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(200);
        buttonPaint.setStrokeWidth(4 * uiScale());
        canvas.drawCircle(jumpCx, jumpCy, r, buttonPaint);
        buttonPaint.setStyle(Paint.Style.FILL);
        hudPaint.setTextSize(30 * uiScale());
        hudPaint.setColor(Color.WHITE);
        hudPaint.setAlpha(255);
        canvas.drawText("JUMP", jumpCx, jumpCy + 11 * uiScale(), hudPaint);
    }

    private void drawArrowButton(Canvas canvas, float cx, float cy, float r,
                                 int dir, boolean pressed) {
        float s = uiScale();
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(pressed ? Color.rgb(255, 180, 90) : Color.WHITE);
        buttonPaint.setAlpha(pressed ? 200 : 70);
        canvas.drawCircle(cx, cy, r * (pressed ? 0.92f : 1.0f), buttonPaint);
        buttonPaint.setStyle(Paint.Style.STROKE);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(220);
        buttonPaint.setStrokeWidth(4 * s);
        canvas.drawCircle(cx, cy, r, buttonPaint);

        Path p = new Path();
        float sr = r * 0.52f;
        p.moveTo(cx + dir * sr, cy);
        p.lineTo(cx - dir * sr * 0.7f, cy - sr * 0.75f);
        p.lineTo(cx - dir * sr * 0.7f, cy + sr * 0.75f);
        p.close();
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(255);
        canvas.drawPath(p, buttonPaint);
        buttonPaint.setStrokeWidth(1);
    }

    // ------------------------------------------------------------ input

    private int zoneAt(float vx, float vy) {
        float slopL = leftR + 14 * uiScale();
        float slopR = rightR + 14 * uiScale();
        float slopJ = jumpR + 16 * uiScale();
        if (Math.hypot(vx - leftCx, vy - leftCy) <= slopL) return BTN_LEFT;
        if (Math.hypot(vx - rightCx, vy - rightCy) <= slopR) return BTN_RIGHT;
        if (Math.hypot(vx - jumpCx, vy - jumpCy) <= slopJ) return BTN_JUMP;
        return 0;
    }

    private void publishMask() {
        int mask = 0;
        for (int b : pointerButtons.values()) mask |= b;
        currentMask = mask;
        nativeButtons(mask);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (surfaceW <= 0 || surfaceH <= 0) return true;

        int action = event.getActionMasked();
        int actionIdx = event.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                float x = event.getX(actionIdx);
                float y = event.getY(actionIdx);
                int id = event.getPointerId(actionIdx);
                if (currentState != STATE_PLAYING) {
                    nativeTap();
                } else {
                    pointerButtons.put(id, zoneAt(x, y));
                }
                break;
            }
            case MotionEvent.ACTION_MOVE: {
                for (int i = 0; i < event.getPointerCount(); i++) {
                    int id = event.getPointerId(i);
                    if (!pointerButtons.containsKey(id)) continue;
                    float x = event.getX(i);
                    float y = event.getY(i);
                    pointerButtons.put(id, zoneAt(x, y));
                }
                break;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL: {
                int id = event.getPointerId(actionIdx);
                pointerButtons.remove(id);
                break;
            }
            default:
                break;
        }
        publishMask();
        return true;
    }
}
