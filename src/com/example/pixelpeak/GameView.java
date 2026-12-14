package com.example.pixelpeak;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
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
 * textured world into an int[] framebuffer, blits it letterboxed to
 * the surface, then draws HUD text and the touch buttons with Canvas
 * in virtual 960x540 coordinates. Multi-touch is tracked per pointer
 * and forwarded to C++ as a button bitmask (left/right/jump), so the
 * player can run and jump at the same time.
 *
 * Audio: menu music ("Pixelland" by Kevin MacLeod, CC BY 3.0) loops
 * while the engine is in the menu state and pauses during play.
 * Short sound effects are synthesized WAVs played through SoundPool.
 */
public class GameView extends SurfaceView implements SurfaceHolder.Callback {

    static {
        System.loadLibrary("pixelpeak");
    }

    // Virtual playfield - must match kWidth/kHeight in cpp/game.h.
    private static final int VIRTUAL_W = 960;
    private static final int VIRTUAL_H = 540;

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

    // Touch button layout in virtual coordinates.
    private static final float LEFT_CX = 88, LEFT_CY = 458, LEFT_R = 54;
    private static final float RIGHT_CX = 202, RIGHT_CY = 458, RIGHT_R = 54;
    private static final float JUMP_CX = 868, JUMP_CY = 452, JUMP_R = 62;

    // Implemented in cpp/jni.cpp -> lib/arm64-v8a/libpixelpeak.so
    private native void nativeReset();
    private native void nativeUpdate(float dtSeconds);
    private native void nativeRender(int[] pixels);
    private native void nativeButtons(int mask);
    private native void nativeTap();
    private native void nativeLoadTiles(int[] pixels, int w, int h);
    private native void nativeLoadChars(int[] pixels, int w, int h);
    private native void nativeLoadBg(int[] pixels, int w, int h);
    private native int nativeScore();
    private native int nativeCoins();
    private native int nativeLives();
    private native int nativeState();
    private native int nativePollSound();

    private final int[] pixels = new int[VIRTUAL_W * VIRTUAL_H];
    private final Bitmap bitmap =
            Bitmap.createBitmap(VIRTUAL_W, VIRTUAL_H, Bitmap.Config.ARGB_8888);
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
        // Letterboxing is recomputed every frame from the canvas size.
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

            nativeRender(pixels);
            bitmap.setPixels(pixels, 0, VIRTUAL_W, 0, 0, VIRTUAL_W, VIRTUAL_H);

            Canvas canvas = null;
            try {
                canvas = getHolder().lockCanvas();
                if (canvas == null) continue;
                canvas.drawColor(Color.BLACK);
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

    /** Blits the engine frame, then draws HUD/buttons in virtual coords. */
    private void drawFrame(Canvas canvas, int state, int score, int coins, int lives) {
        int vw = canvas.getWidth();
        int vh = canvas.getHeight();
        float scale = Math.min(vw / (float) VIRTUAL_W, vh / (float) VIRTUAL_H);
        float ox = (vw - VIRTUAL_W * scale) / 2f;
        float oy = (vh - VIRTUAL_H * scale) / 2f;
        RectF dst = new RectF(ox, oy, ox + VIRTUAL_W * scale, oy + VIRTUAL_H * scale);
        canvas.drawBitmap(bitmap, null, dst, null);

        canvas.save();
        canvas.translate(ox, oy);
        canvas.scale(scale, scale);
        if (state == STATE_PLAYING || state == STATE_GAME_OVER || state == STATE_WIN) {
            drawHud(canvas, state, score, coins, lives);
        }
        if (state == STATE_MENU) drawMenu(canvas);
        if (state == STATE_PLAYING) drawButtons(canvas);
        if (state == STATE_GAME_OVER) drawEndPanel(canvas, score, false);
        if (state == STATE_WIN) drawEndPanel(canvas, score, true);
        canvas.restore();
    }

    private void drawTextShadowed(Canvas canvas, String text, float x, float y,
                                  float size, int color) {
        hudPaint.setTextSize(size);
        hudPaint.setColor(Color.rgb(24, 48, 38));
        hudPaint.setAlpha(220);
        canvas.drawText(text, x + 3, y + 3, hudPaint);
        hudPaint.setColor(color);
        hudPaint.setAlpha(255);
        canvas.drawText(text, x, y, hudPaint);
    }

    private void drawHud(Canvas canvas, int state, int score, int coins, int lives) {
        hudPaint.setTextAlign(Paint.Align.LEFT);
        drawTextShadowed(canvas, "SCORE " + score, 26, 44, 34, Color.WHITE);
        // Coin icon + counter.
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(255, 196, 40));
        buttonPaint.setAlpha(255);
        canvas.drawCircle(38, 78, 11, buttonPaint);
        buttonPaint.setColor(Color.rgb(214, 144, 20));
        canvas.drawCircle(38, 78, 6, buttonPaint);
        hudPaint.setTextAlign(Paint.Align.LEFT);
        drawTextShadowed(canvas, "x " + coins, 56, 90, 30, Color.WHITE);
        hudPaint.setTextAlign(Paint.Align.CENTER);

        // Lives as little hearts, top right.
        for (int i = 0; i < Math.max(0, lives); i++) {
            drawHeart(canvas, VIRTUAL_W - 44 - i * 42, 40, 15,
                    Color.rgb(255, 92, 120));
        }
        if (state == STATE_PLAYING) {
            hudPaint.setAlpha(200);
            drawTextShadowed(canvas, "LEFT / RIGHT TO RUN - JUMP TO HOP, STOMP BADDIES",
                    VIRTUAL_W / 2f, VIRTUAL_H - 14, 19, Color.WHITE);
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
        // Soft dark panel behind the title for legibility.
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(20, 40, 34));
        buttonPaint.setAlpha(110);
        canvas.drawRoundRect(180, 36, 780, 208, 26, 26, buttonPaint);
        buttonPaint.setAlpha(255);

        drawTextShadowed(canvas, "PIXEL PEAK", VIRTUAL_W / 2f, 118, 86,
                Color.rgb(126, 255, 170));
        drawTextShadowed(canvas, "A  TINY  MEADOW  ADVENTURE", VIRTUAL_W / 2f,
                162, 28, Color.rgb(255, 220, 120));

        float pulse = 0.6f + 0.4f * (float) Math.sin(System.currentTimeMillis() / 300.0);
        hudPaint.setAlpha((int) (255 * pulse));
        hudPaint.setTextSize(42);
        hudPaint.setColor(Color.WHITE);
        canvas.drawText("TAP TO START", VIRTUAL_W / 2f, 270, hudPaint);
        hudPaint.setAlpha(255);

        if (highScore > 0) {
            drawTextShadowed(canvas, "BEST " + highScore, VIRTUAL_W / 2f, 312,
                    26, Color.rgb(255, 220, 120));
        }
        // Credits (tile atlas is CC0, music is CC BY - see ATTRIBUTION.md).
        Paint credit = new Paint(Paint.ANTI_ALIAS_FLAG);
        credit.setTextAlign(Paint.Align.CENTER);
        credit.setTextSize(19);
        credit.setColor(Color.rgb(28, 58, 46));
        credit.setAlpha(230);
        canvas.drawText("Tiles: Kenney Pixel Platformer (CC0)   Music: Pixelland "
                        + "by Kevin MacLeod (CC BY 3.0)",
                VIRTUAL_W / 2f + 2, VIRTUAL_H - 36, credit);
        credit.setColor(Color.WHITE);
        canvas.drawText("Tiles: Kenney Pixel Platformer (CC0)   Music: Pixelland "
                        + "by Kevin MacLeod (CC BY 3.0)",
                VIRTUAL_W / 2f, VIRTUAL_H - 38, credit);
    }

    private void drawEndPanel(Canvas canvas, int score, boolean won) {
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(16, 28, 24));
        buttonPaint.setAlpha(165);
        canvas.drawRect(0, 0, VIRTUAL_W, VIRTUAL_H, buttonPaint);
        buttonPaint.setAlpha(255);

        drawTextShadowed(canvas, won ? "YOU DID IT!" : "GAME OVER",
                VIRTUAL_W / 2f, 216, 78,
                won ? Color.rgb(255, 220, 120) : Color.rgb(255, 140, 140));
        drawTextShadowed(canvas, "SCORE " + score, VIRTUAL_W / 2f, 282, 42,
                Color.WHITE);
        if (newHighScore) {
            drawTextShadowed(canvas, "NEW BEST!", VIRTUAL_W / 2f, 326, 32,
                    Color.rgb(126, 255, 170));
        } else if (highScore > 0) {
            drawTextShadowed(canvas, "BEST " + highScore, VIRTUAL_W / 2f, 326,
                    32, Color.rgb(255, 220, 120));
        }
        float pulse = 0.6f + 0.4f * (float) Math.sin(System.currentTimeMillis() / 300.0);
        hudPaint.setAlpha((int) (255 * pulse));
        hudPaint.setTextSize(36);
        hudPaint.setColor(Color.WHITE);
        canvas.drawText(won ? "TAP FOR MENU" : "TAP TO TRY AGAIN",
                VIRTUAL_W / 2f, 396, hudPaint);
        hudPaint.setAlpha(255);
    }

    private void drawButtons(Canvas canvas) {
        int mask = currentMask;
        drawArrowButton(canvas, LEFT_CX, LEFT_CY, LEFT_R, -1,
                (mask & BTN_LEFT) != 0);
        drawArrowButton(canvas, RIGHT_CX, RIGHT_CY, RIGHT_R, 1,
                (mask & BTN_RIGHT) != 0);

        // Jump button (orange).
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.rgb(255, 140, 60));
        buttonPaint.setAlpha((mask & BTN_JUMP) != 0 ? 255 : 215);
        float r = JUMP_R * ((mask & BTN_JUMP) != 0 ? 0.92f : 1.0f);
        canvas.drawCircle(JUMP_CX, JUMP_CY, r, buttonPaint);
        buttonPaint.setStyle(Paint.Style.STROKE);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(200);
        buttonPaint.setStrokeWidth(4);
        canvas.drawCircle(JUMP_CX, JUMP_CY, r, buttonPaint);
        buttonPaint.setStyle(Paint.Style.FILL);
        hudPaint.setTextSize(30);
        hudPaint.setColor(Color.WHITE);
        hudPaint.setAlpha(255);
        canvas.drawText("JUMP", JUMP_CX, JUMP_CY + 11, hudPaint);
    }

    private void drawArrowButton(Canvas canvas, float cx, float cy, float r,
                                 int dir, boolean pressed) {
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(pressed ? Color.rgb(255, 180, 90) : Color.WHITE);
        buttonPaint.setAlpha(pressed ? 200 : 70);
        canvas.drawCircle(cx, cy, r * (pressed ? 0.92f : 1.0f), buttonPaint);
        buttonPaint.setStyle(Paint.Style.STROKE);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(220);
        buttonPaint.setStrokeWidth(4);
        canvas.drawCircle(cx, cy, r, buttonPaint);

        Path p = new Path();
        float s = r * 0.52f;
        p.moveTo(cx + dir * s, cy);
        p.lineTo(cx - dir * s * 0.7f, cy - s * 0.75f);
        p.lineTo(cx - dir * s * 0.7f, cy + s * 0.75f);
        p.close();
        buttonPaint.setStyle(Paint.Style.FILL);
        buttonPaint.setColor(Color.WHITE);
        buttonPaint.setAlpha(255);
        canvas.drawPath(p, buttonPaint);
        buttonPaint.setStrokeWidth(1);
    }

    // ------------------------------------------------------------ input

    private int zoneAt(float vx, float vy) {
        if (Math.hypot(vx - LEFT_CX, vy - LEFT_CY) <= LEFT_R + 14) return BTN_LEFT;
        if (Math.hypot(vx - RIGHT_CX, vy - RIGHT_CY) <= RIGHT_R + 14) return BTN_RIGHT;
        if (Math.hypot(vx - JUMP_CX, vy - JUMP_CY) <= JUMP_R + 16) return BTN_JUMP;
        return 0;
    }

    private void publishMask() {
        int mask = 0;
        for (int b : pointerButtons.values()) mask |= b;
        currentMask = mask;
        nativeButtons(mask);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int vw = getWidth();
        int vh = getHeight();
        if (vw == 0 || vh == 0) return true;
        float scale = Math.min(vw / (float) VIRTUAL_W, vh / (float) VIRTUAL_H);
        float ox = (vw - VIRTUAL_W * scale) / 2f;
        float oy = (vh - VIRTUAL_H * scale) / 2f;

        int action = event.getActionMasked();
        int actionIdx = event.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                float x = (event.getX(actionIdx) - ox) / scale;
                float y = (event.getY(actionIdx) - oy) / scale;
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
                    float x = (event.getX(i) - ox) / scale;
                    float y = (event.getY(i) - oy) / scale;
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
