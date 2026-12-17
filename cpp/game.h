#pragma once

#include <cstdint>
#include <vector>

// Pixel Peak engine.
//
// Everything gameplay-related lives here in plain C++17 with no Android
// or JNI dependencies: physics, tile collision, enemies, pickups, the
// level, particles and a software renderer that draws textured tiles
// (from Kenney's CC0 "Pixel Platformer" atlas) into a 32-bit pixel
// buffer (0xAARRGGBB). The Java shell owns the window, touch buttons,
// HUD text and audio (menu music + sound effects), and hands the atlas
// pixels to C++ once at startup via loadAtlas().

namespace pixelpeak {

constexpr int kTile = 36;      // on-screen tile size (18px source x2)
constexpr int kCols = 180;     // level width in tiles
constexpr int kRows = 15;      // level height in tiles (540 / 36)

// Must match the constants in GameView.java.
enum class State : int {
    Menu = 0,
    Playing = 1,
    GameOver = 2,
    Win = 3,
};

// Must match the EVENT_* constants in GameView.java.
enum class SoundEvent : int {
    Jump = 0,
    Coin = 1,
    Stomp = 2,
    Hurt = 3,
    Start = 4,
    Checkpoint = 5,
    Win = 6,
    GameOver = 7,
    Heart = 8,
    Gem = 9,
};

// Touch button bits (must match GameView.java).
constexpr int kBtnLeft = 1;
constexpr int kBtnRight = 2;
constexpr int kBtnJump = 4;

// Tile indices in Kenney's tilemap.png (18px tiles, 20 columns).
namespace tile {
constexpr int kGrassTop = 1;
constexpr int kDirt = 5;
constexpr int kDirtSpeck = 121;
constexpr int kCrate = 26;
constexpr int kPlank = 41;       // one-way platform top
constexpr int kPlankEndL = 40;
constexpr int kPlankEndR = 43;
constexpr int kRedPlat = 13;     // one-way
constexpr int kLeafPlat = 77;    // one-way
constexpr int kStonePlat = 149;  // one-way
constexpr int kGem = 67;
constexpr int kHeart = 44;
constexpr int kCoin = 152;
constexpr int kDoorTop = 110;
constexpr int kDoorMid = 130;
constexpr int kDoorBot = 150;
constexpr int kSprout = 124;
constexpr int kPine = 126;
constexpr int kMushroom = 128;
constexpr int kSign = 84;
constexpr int kBush = 98;
constexpr int kLamp = 129;
constexpr int kFlagPole = 111;
constexpr int kCloudTile = 154;
}  // namespace tile

// Indices in tilemap-characters.png (24px tiles, 9 columns).
namespace chr {
constexpr int kPlayerIdle = 0;
constexpr int kPlayerRun = 1;
constexpr int kWalkerA = 11;   // yellow square, calm
constexpr int kWalkerB = 12;   // yellow square, angry
constexpr int kRobotA = 15;
constexpr int kRobotB = 16;
constexpr int kRobotC = 17;
constexpr int kBatA = 24;
constexpr int kBatB = 25;
constexpr int kBatC = 26;
}  // namespace chr

// Indices in tilemap-backgrounds.png (24px tiles, 8 columns).
namespace bg {
constexpr int kHills0 = 8;
constexpr int kHills1 = 9;
constexpr int kHills2 = 10;
constexpr int kHills3 = 11;
constexpr int kCloud = 154;  // in the tiles atlas, not bg
}  // namespace bg

struct Atlas {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
    int tile = 0;
    int cols = 0;
    bool loaded() const { return w > 0 && h > 0 && !px.empty(); }
};

struct Particle {
    float x, y, vx, vy, life, maxLife;
    uint32_t color;
    float size;
};

enum class EnemyKind : int { Walker = 0, Robot = 1, Bat = 2 };

struct Enemy {
    EnemyKind kind;
    float x, y;        // top-left of collision box
    float w, h;
    float vx;
    float anchorX;     // bat patrol centre
    float baseY;       // bat hover centre
    int hp;
    int dir;           // +1 right, -1 left
    float animT;
    float deadT;       // >=0 while dying (squash animation)
    bool alive = true;
};

struct Pickup {
    int kind;          // 0 coin, 1 gem, 2 heart
    float x, y;
    bool taken = false;
    float phase;
};

struct Decor {
    int atlasTile;     // tile index in tiles atlas
    float x, y;        // top-left in world px
    int w, h;
};

class Game {
public:
    Game();

    // Atlas pixels are 0xAARRGGBB, row-major. Called once by Java.
    void loadTiles(const uint32_t *px, int w, int h);
    void loadChars(const uint32_t *px, int w, int h);
    void loadBg(const uint32_t *px, int w, int h);

    void reset();                  // back to menu, level rebuilt
    void startGame();              // reset run state, enter Playing
    void setRenderSize(int w, int h);  // called when the surface size changes
    void setButtons(int mask);     // kBtn* bits from touch buttons
    void tap();                    // menu -> start, end screens -> menu
    void update(float dtSeconds);
    void render(uint32_t *pixels, int width, int height);

    [[nodiscard]] State state() const { return state_; }
    [[nodiscard]] int score() const { return score_; }
    [[nodiscard]] int coins() const { return coins_; }
    [[nodiscard]] int lives() const { return lives_; }
    [[nodiscard]] int pollSoundEvent() {
        if (soundQueue_.empty()) return -1;
        int e = soundQueue_.front();
        soundQueue_.erase(soundQueue_.begin());
        return e;
    }

    // Test hooks (used by the headless ctypes checks; harmless in app).
    [[nodiscard]] float playerX() const { return player_.x; }
    [[nodiscard]] float playerY() const { return player_.y; }
    [[nodiscard]] bool playerGrounded() const { return grounded_; }
    [[nodiscard]] float cameraX() const { return cameraX_; }
    void debugTeleport(float x, float y);

private:
    struct Body {
        float x = 0, y = 0, w = 26, h = 40;
        float vx = 0, vy = 0;
    };

    void buildLevel();
    void groundRun(int x0, int x1);                 // grass top + dirt row
    void fillBlock(int x0, int x1, int topRow);     // solid column stack
    void platform(int x, int row, int len, int tileIdx);
    void coinLine(float wx, float wy, int n, float dx);
    void coinArc(float wx, float wy, int n);
    void addEnemy(EnemyKind kind, float tx, float groundTopY);
    void respawn();
    void die();
    void winLevel();

    int tileAt(int tx, int ty) const;
    static bool isOneWay(int t);
    bool solidAt(float px, float py) const;
    bool oneWayAt(float px, float py) const;
    bool moveBody(Body &b, float dt);  // returns true if it landed
    float groundAhead(float x, float y) const;  // for enemy edge check

    void updatePlayer(float dt);
    void updateEnemies(float dt);
    void updateParticles(float dt);
    void burst(float x, float y, int n, uint32_t color, float speed);
    void pushSound(SoundEvent e) { soundQueue_.push_back(static_cast<int>(e)); }

    // Drawing helpers (all alpha-blend over the framebuffer).
    static void blendPx(uint32_t *p, int w, int h, int x, int y, uint32_t c);
    static void fillRect(uint32_t *p, int w, int h, float x, float y,
                         float rw, float rh, uint32_t argb, float alpha);
    static void fillCircle(uint32_t *p, int w, int h, float cx, float cy,
                           float r, uint32_t argb, float alpha);
    void drawTile(uint32_t *p, int w, int h, const Atlas &at, int idx,
                  float dx, float dy, float dw, float dh, bool flip,
                  float alpha) const;
    void drawSky(uint32_t *p, int w, int h) const;
    void drawBackground(uint32_t *p, int w, int h) const;

    Atlas tiles_, chars_, bg_;
    std::vector<int> grid_;  // kCols*kRows tile indices, -1 = empty

    State state_ = State::Menu;
    float time_ = 0;
    float cameraX_ = 0;
    int renderW_ = 960;   // current surface width in pixels
    int renderH_ = 540;   // current surface height in pixels

    Body player_;
    bool grounded_ = false;
    int facing_ = 1;
    float coyoteT_ = 0;
    float jumpBufferT_ = 0;
    bool jumpHeld_ = false;
    bool jumpCutDone_ = false;
    float invulnT_ = 0;
    float hurtLockT_ = 0;
    float animT_ = 0;

    int buttons_ = 0;
    int prevButtons_ = 0;

    std::vector<Enemy> enemies_;
    std::vector<Pickup> pickups_;
    std::vector<Decor> decor_;
    std::vector<Particle> particles_;

    int score_ = 0;
    int coins_ = 0;
    int lives_ = 3;
    float respawnX_ = 0, respawnY_ = 0;
    float doorX_ = 0, doorY_ = 0;  // world px of door (top-left)
    float checkpointX_ = 0;
    bool checkpointDone_ = false;
    float winT_ = 0;

    std::vector<int> soundQueue_;
};

}  // namespace pixelpeak
