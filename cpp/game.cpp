#include "game.h"

#include <algorithm>
#include <cmath>

namespace pixelpeak {
namespace {

constexpr float kGravity = 1550.0f;
constexpr float kMaxFall = 900.0f;
constexpr float kRunSpeed = 265.0f;
constexpr float kGroundAccel = 2600.0f;
constexpr float kAirAccel = 1800.0f;
constexpr float kFriction = 3000.0f;
constexpr float kJumpVel = 650.0f;

float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

uint32_t argb(int r, int g, int b) {
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

uint32_t lerpColor(uint32_t a, uint32_t b, float t) {
    int r = static_cast<int>(((a >> 16) & 0xFF) * (1 - t) + ((b >> 16) & 0xFF) * t);
    int g = static_cast<int>(((a >> 8) & 0xFF) * (1 - t) + ((b >> 8) & 0xFF) * t);
    int bl = static_cast<int>((a & 0xFF) * (1 - t) + (b & 0xFF) * t);
    return argb(r, g, bl);
}

bool overlaps(float ax, float ay, float aw, float ah,
              float bx, float by, float bw, float bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

}  // namespace

Game::Game() { buildLevel(); }

void Game::loadTiles(const uint32_t *px, int w, int h) {
    tiles_.px.assign(px, px + static_cast<size_t>(w) * h);
    tiles_.w = w; tiles_.h = h; tiles_.tile = 18; tiles_.cols = 20;
}
void Game::loadChars(const uint32_t *px, int w, int h) {
    chars_.px.assign(px, px + static_cast<size_t>(w) * h);
    chars_.w = w; chars_.h = h; chars_.tile = 24; chars_.cols = 9;
}
void Game::loadBg(const uint32_t *px, int w, int h) {
    bg_.px.assign(px, px + static_cast<size_t>(w) * h);
    bg_.w = w; bg_.h = h; bg_.tile = 24; bg_.cols = 8;
}

// ------------------------------------------------------------------ level

int Game::tileAt(int tx, int ty) const {
    if (tx < 0 || tx >= kCols || ty < 0 || ty >= kRows) return -1;
    return grid_[ty * kCols + tx];
}

bool Game::isOneWay(int t) {
    switch (t) {
        case tile::kPlank: case tile::kPlankEndL: case tile::kPlankEndR:
        case 42: case tile::kRedPlat: case 14: case 15:
        case tile::kLeafPlat: case 78: case 79: case 76:
        case tile::kStonePlat: case 148:
            return true;
        default:
            return false;
    }
}

bool Game::solidAt(float px, float py) const {
    int tx = static_cast<int>(std::floor(px / kTile));
    int ty = static_cast<int>(std::floor(py / kTile));
    if (tx < 0 || tx >= kCols) return true;
    if (ty < 0 || ty >= kRows) return false;
    int t = tileAt(tx, ty);
    return t >= 0 && !isOneWay(t);
}

bool Game::oneWayAt(float px, float py) const {
    int tx = static_cast<int>(std::floor(px / kTile));
    int ty = static_cast<int>(std::floor(py / kTile));
    if (tx < 0 || tx >= kCols || ty < 0 || ty >= kRows) return false;
    int t = tileAt(tx, ty);
    return t >= 0 && isOneWay(t);
}

void Game::groundRun(int x0, int x1) {
    for (int x = x0; x <= x1; ++x) {
        if (x < 0 || x >= kCols) continue;
        grid_[13 * kCols + x] = tile::kGrassTop;
        grid_[14 * kCols + x] = (x % 3 == 0) ? tile::kDirtSpeck : tile::kDirt;
    }
}

void Game::fillBlock(int x0, int x1, int topRow) {
    for (int x = x0; x <= x1; ++x) {
        if (x < 0 || x >= kCols) continue;
        for (int y = topRow; y < kRows; ++y) {
            grid_[y * kCols + x] = (y == topRow) ? tile::kGrassTop
                : ((x + y) % 3 == 0 ? tile::kDirtSpeck : tile::kDirt);
        }
    }
}

void Game::platform(int x, int row, int len, int tileIdx) {
    for (int i = 0; i < len; ++i) {
        int tx = x + i;
        if (tx < 0 || tx >= kCols) continue;
        int t = tileIdx;
        if (tileIdx == tile::kPlank) t = (i == 0) ? tile::kPlankEndL
                                                  : (i == len - 1 ? tile::kPlankEndR : tile::kPlank);
        grid_[row * kCols + tx] = t;
    }
}

void Game::coinLine(float wx, float wy, int n, float dx) {
    for (int i = 0; i < n; ++i)
        pickups_.push_back(Pickup{0, wx + i * dx, wy, false, i * 0.7f});
}

void Game::coinArc(float wx, float wy, int n) {
    for (int i = 0; i < n; ++i) {
        float t = n <= 1 ? 0.5f : static_cast<float>(i) / (n - 1);
        float x = wx + i * 34.0f;
        float y = wy - std::sin(t * 3.14159f) * 52.0f;
        pickups_.push_back(Pickup{0, x, y, false, i * 0.7f});
    }
}

void Game::addEnemy(EnemyKind kind, float tx, float groundTopY) {
    Enemy e{};
    e.kind = kind;
    e.dir = -1;
    e.hp = 1;
    e.animT = tx * 0.13f;
    e.deadT = -1;
    e.alive = true;
    switch (kind) {
        case EnemyKind::Walker:
            e.x = tx * kTile; e.w = 30; e.h = 26;
            e.y = groundTopY - e.h; e.vx = -55; break;
        case EnemyKind::Robot:
            e.x = tx * kTile; e.w = 32; e.h = 38; e.hp = 2;
            e.y = groundTopY - e.h; e.vx = -38; break;
        case EnemyKind::Bat:
            e.x = tx * kTile; e.w = 30; e.h = 20;
            e.anchorX = e.x; e.baseY = groundTopY - 130;
            e.y = e.baseY; e.vx = 0; break;
    }
    enemies_.push_back(e);
}

void Game::buildLevel() {
    grid_.assign(kCols * kRows, -1);
    enemies_.clear();
    pickups_.clear();
    decor_.clear();
    particles_.clear();
    checkpointDone_ = false;
    checkpointX_ = 90.0f * kTile;

    const float gTop = 13.0f * kTile;  // 468, top of the ground row

    // -- Segment 1: start meadow (sign, first coins, first walker)
    groundRun(0, 24);
    coinLine(5 * kTile, gTop - 52, 4, 36);
    decor_.push_back(Decor{tile::kSign, 3.2f * kTile, gTop - 36, 36, 36});
    decor_.push_back(Decor{tile::kSprout, 9 * kTile + 6, gTop - 30, 24, 30});
    decor_.push_back(Decor{tile::kBush, 14 * kTile, gTop - 36, 36, 36});
    addEnemy(EnemyKind::Walker, 19, gTop);

    // pit 25-27

    // -- Segment 2: plank platform with coins
    groundRun(28, 39);
    platform(31, 10, 4, tile::kPlank);
    coinLine(31.3f * kTile, 10 * kTile - 34, 4, 36);
    decor_.push_back(Decor{tile::kPine, 36 * kTile, gTop - 64, 40, 64});
    addEnemy(EnemyKind::Walker, 37, gTop);

    // pit 40-43

    // -- Segment 3: stairs up to a plateau, bat overhead
    groundRun(44, 46);
    fillBlock(47, 48, 12);
    fillBlock(49, 52, 11);
    fillBlock(53, 56, 11);
    groundRun(57, 58);
    coinArc(47 * kTile, 11 * kTile - 110, 4);
    pickups_.push_back(Pickup{1, 54 * kTile + 4, 11 * kTile - 44, false, 0});
    addEnemy(EnemyKind::Bat, 51, gTop);

    // pit 59-61

    // -- Segment 4: leaf platform; stepping plank over the next pit
    groundRun(62, 78);
    platform(66, 10, 5, tile::kLeafPlat);
    coinLine(66.4f * kTile, 10 * kTile - 34, 5, 36);
    decor_.push_back(Decor{tile::kMushroom, 72 * kTile + 4, gTop - 38, 28, 38});
    addEnemy(EnemyKind::Walker, 74, gTop);
    addEnemy(EnemyKind::Robot, 77, gTop);

    platform(80, 11, 2, tile::kPlank);  // stepping stone in pit 79-82

    // -- Segment 5: checkpoint meadow and a high plateau with the gem
    groundRun(83, 98);
    fillBlock(94, 95, 12);
    fillBlock(96, 98, 11);
    coinLine(94.3f * kTile, 11 * kTile - 34, 3, 36);
    pickups_.push_back(Pickup{1, 96.5f * kTile, 11 * kTile - 46, false, 1.3f});
    decor_.push_back(Decor{tile::kLamp, 88 * kTile + 8, gTop - 46, 24, 46});
    addEnemy(EnemyKind::Bat, 89, gTop);
    addEnemy(EnemyKind::Walker, 92, gTop);

    // pit 99-102

    // -- Segment 6: red platforms, mixed ground patrols
    groundRun(103, 118);
    platform(107, 10, 4, tile::kRedPlat);
    coinArc(106 * kTile, 10 * kTile - 24, 5);
    addEnemy(EnemyKind::Walker, 105, gTop);
    addEnemy(EnemyKind::Walker, 114, gTop);
    addEnemy(EnemyKind::Robot, 117, gTop);

    // pit 119-121

    // -- Segment 7: plank run with a heart; final approach
    groundRun(122, 138);
    platform(126, 10, 5, tile::kPlank);
    coinLine(126.4f * kTile, 10 * kTile - 34, 2, 36);
    pickups_.push_back(Pickup{2, 128.3f * kTile, 10 * kTile - 42, false, 0.4f});
    coinLine(128 * kTile, 10 * kTile - 34, 3, 36);
    addEnemy(EnemyKind::Bat, 131, gTop);
    addEnemy(EnemyKind::Walker, 134, gTop);
    addEnemy(EnemyKind::Walker, 137, gTop);

    // pit 139-142

    // -- Segment 8: pyramid stairs, then the door at the far end
    groundRun(143, 179);
    fillBlock(147, 148, 12);
    fillBlock(149, 150, 11);
    fillBlock(151, 152, 10);
    coinArc(146 * kTile, 10 * kTile - 30, 5);
    addEnemy(EnemyKind::Robot, 157, gTop);
    addEnemy(EnemyKind::Walker, 161, gTop);
    addEnemy(EnemyKind::Bat, 166, gTop);
    decor_.push_back(Decor{tile::kPine, 156 * kTile, gTop - 64, 40, 64});
    decor_.push_back(Decor{tile::kSprout, 164 * kTile + 6, gTop - 30, 24, 30});

    doorX_ = 172.0f * kTile;
    doorY_ = gTop - 3.0f * kTile;

    respawnX_ = 2.0f * kTile;
    respawnY_ = gTop - player_.h - 2;
    player_.x = respawnX_;
    player_.y = respawnY_;
    player_.vx = player_.vy = 0;
    cameraX_ = 0;
}

void Game::reset() {
    state_ = State::Menu;
    score_ = 0;
    coins_ = 0;
    lives_ = 3;
    buttons_ = 0;
    prevButtons_ = 0;
    invulnT_ = 0;
    hurtLockT_ = 0;
    buildLevel();
}

void Game::startGame() {
    score_ = 0;
    coins_ = 0;
    lives_ = 3;
    buttons_ = 0;
    prevButtons_ = 0;
    invulnT_ = 0;
    hurtLockT_ = 0;
    buildLevel();
    state_ = State::Playing;
    pushSound(SoundEvent::Start);
}

void Game::tap() {
    if (state_ == State::Menu) {
        startGame();
    } else if (state_ == State::GameOver || state_ == State::Win) {
        reset();
    }
}

void Game::setButtons(int mask) { buttons_ = mask; }

void Game::setRenderSize(int w, int h) {
    renderW_ = w;
    renderH_ = h;
}

void Game::debugTeleport(float x, float y) {
    player_.x = x;
    player_.y = y;
    player_.vx = player_.vy = 0;
    grounded_ = false;
    cameraX_ = clampf(x + player_.w * 0.5f - renderW_ * 0.5f, 0,
                      kCols * kTile - renderW_);
}

void Game::respawn() {
    player_.x = respawnX_;
    player_.y = respawnY_;
    player_.vx = player_.vy = 0;
    invulnT_ = 1.4f;
    hurtLockT_ = 0;
    cameraX_ = clampf(player_.x - renderW_ * 0.5f, 0, kCols * kTile - renderW_);
}

void Game::die() {
    lives_--;
    pushSound(SoundEvent::Hurt);
    burst(player_.x + player_.w * 0.5f, player_.y + player_.h * 0.5f, 16,
          0xFFFF6B6B, 220);
    if (lives_ <= 0) {
        state_ = State::GameOver;
        pushSound(SoundEvent::GameOver);
    } else {
        respawn();
    }
}

void Game::winLevel() {
    state_ = State::Win;
    winT_ = 0;
    score_ += lives_ * 200;
    pushSound(SoundEvent::Win);
}

// ---------------------------------------------------------------- physics

bool Game::moveBody(Body &b, float dt) {
    bool landed = false;
    // Horizontal
    b.x += b.vx * dt;
    if (b.vx > 0) {
        float right = b.x + b.w;
        int tx = static_cast<int>(std::floor(right / kTile));
        int ty0 = static_cast<int>(std::floor((b.y + 1) / kTile));
        int ty1 = static_cast<int>(std::floor((b.y + b.h - 1) / kTile));
        for (int ty = ty0; ty <= ty1; ++ty) {
            if (solidAt(tx * kTile + 1, ty * kTile + kTile * 0.5f)) {
                b.x = tx * kTile - b.w - 0.01f;
                b.vx = 0;
                break;
            }
        }
    } else if (b.vx < 0) {
        int tx = static_cast<int>(std::floor(b.x / kTile));
        int ty0 = static_cast<int>(std::floor((b.y + 1) / kTile));
        int ty1 = static_cast<int>(std::floor((b.y + b.h - 1) / kTile));
        for (int ty = ty0; ty <= ty1; ++ty) {
            if (solidAt(tx * kTile + kTile - 1, ty * kTile + kTile * 0.5f)) {
                b.x = (tx + 1) * kTile + 0.01f;
                b.vx = 0;
                break;
            }
        }
    }
    if (b.x < 0) { b.x = 0; b.vx = 0; }
    float maxX = kCols * kTile - b.w;
    if (b.x > maxX) { b.x = maxX; b.vx = 0; }

    // Vertical
    float prevBottom = b.y + b.h;
    b.y += b.vy * dt;
    if (b.vy > 0) {
        float bottom = b.y + b.h;
        int ty = static_cast<int>(std::floor(bottom / kTile));
        int tx0 = static_cast<int>(std::floor((b.x + 1) / kTile));
        int tx1 = static_cast<int>(std::floor((b.x + b.w - 1) / kTile));
        for (int tx = tx0; tx <= tx1; ++tx) {
            float sx = tx * kTile + kTile * 0.5f;
            float sy = ty * kTile + kTile * 0.5f;
            bool full = solidAt(sx, sy);
            bool one = oneWayAt(sx, sy) && prevBottom <= ty * kTile + 2.0f;
            if (full || one) {
                b.y = ty * kTile - b.h;
                b.vy = 0;
                landed = true;
                break;
            }
        }
    } else if (b.vy < 0) {
        int ty = static_cast<int>(std::floor(b.y / kTile));
        int tx0 = static_cast<int>(std::floor((b.x + 1) / kTile));
        int tx1 = static_cast<int>(std::floor((b.x + b.w - 1) / kTile));
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (solidAt(tx * kTile + kTile * 0.5f, ty * kTile + kTile * 0.5f)) {
                b.y = (ty + 1) * kTile + 0.01f;
                b.vy = 0;
                break;
            }
        }
    }
    return landed;
}

void Game::updatePlayer(float dt) {
    bool left = (buttons_ & kBtnLeft) != 0;
    bool right = (buttons_ & kBtnRight) != 0;
    bool jump = (buttons_ & kBtnJump) != 0;
    bool jumpPressed = jump && !(prevButtons_ & kBtnJump);
    if (jumpPressed) jumpBufferT_ = 0.12f;
    if (!jump) jumpHeld_ = false;

    if (hurtLockT_ > 0) hurtLockT_ -= dt;
    if (invulnT_ > 0) invulnT_ -= dt;
    if (jumpBufferT_ > 0) jumpBufferT_ -= dt;
    if (coyoteT_ > 0) coyoteT_ -= dt;

    float accel = grounded_ ? kGroundAccel : kAirAccel;
    if (hurtLockT_ <= 0) {
        if (left && !right) {
            player_.vx = std::max(-kRunSpeed, player_.vx - accel * dt);
            facing_ = -1;
        } else if (right && !left) {
            player_.vx = std::min(kRunSpeed, player_.vx + accel * dt);
            facing_ = 1;
        } else if (grounded_) {
            float d = kFriction * dt;
            if (player_.vx > 0) player_.vx = std::max(0.0f, player_.vx - d);
            else player_.vx = std::min(0.0f, player_.vx + d);
        }
    }

    if ((grounded_ || coyoteT_ > 0) && jumpBufferT_ > 0) {
        player_.vy = -kJumpVel;
        grounded_ = false;
        coyoteT_ = 0;
        jumpBufferT_ = 0;
        jumpHeld_ = true;
        jumpCutDone_ = false;
        pushSound(SoundEvent::Jump);
        burst(player_.x + player_.w * 0.5f, player_.y + player_.h, 5,
              0xFFFFFFFF, 70);
    }
    // Variable jump height: releasing early halves the upward speed.
    if (!jump && jumpHeld_ && !jumpCutDone_ && player_.vy < 0) {
        player_.vy *= 0.5f;
        jumpCutDone_ = true;
        jumpHeld_ = false;
    }

    player_.vy = std::min(kMaxFall, player_.vy + kGravity * dt);
    bool wasGrounded = grounded_;
    grounded_ = moveBody(player_, dt);
    if (wasGrounded && !grounded_ && player_.vy >= 0) coyoteT_ = 0.10f;
    if (grounded_) {
        coyoteT_ = 0.10f;
        if (!wasGrounded && std::abs(player_.vx) > 0) {
            burst(player_.x + player_.w * 0.5f, player_.y + player_.h, 4,
                  0xFFFFFFFF, 55);
        }
    }
    if (std::abs(player_.vx) > 12 && grounded_) animT_ += dt;
    else animT_ = 0;

    // Fell into a pit.
    if (player_.y > renderH_ + 80) die();

    // Checkpoint flag at tile 90.
    if (!checkpointDone_ && player_.x > checkpointX_) {
        checkpointDone_ = true;
        respawnX_ = checkpointX_ + 8;
        respawnY_ = 13.0f * kTile - player_.h - 2;
        pushSound(SoundEvent::Checkpoint);
        burst(checkpointX_ + 14, 13.0f * kTile - 90, 12, 0xFF7BE495, 150);
    }

    // Reached the door (generous trigger: jumping through the doorway
    // arch also counts, so a leap cannot sail clean over the goal).
    if (overlaps(player_.x, player_.y, player_.w, player_.h,
                 doorX_ - 16, doorY_ - 96, kTile + 32, 3 * kTile + 96)) {
        winLevel();
        return;
    }

    // Pickups.
    for (auto &p : pickups_) {
        if (p.taken) continue;
        float sz = p.kind == 0 ? 26 : 34;
        if (!overlaps(player_.x, player_.y, player_.w, player_.h,
                      p.x, p.y, sz, sz)) continue;
        p.taken = true;
        float cx = p.x + sz * 0.5f, cy = p.y + sz * 0.5f;
        if (p.kind == 0) {
            coins_++; score_ += 50;
            pushSound(SoundEvent::Coin);
            burst(cx, cy, 7, 0xFFFFD94D, 110);
        } else if (p.kind == 1) {
            score_ += 500;
            pushSound(SoundEvent::Gem);
            burst(cx, cy, 14, 0xFF7BE0FF, 170);
        } else {
            lives_ = std::min(5, lives_ + 1);
            score_ += 200;
            pushSound(SoundEvent::Heart);
            burst(cx, cy, 12, 0xFFFF7B9C, 150);
        }
    }
}

void Game::updateEnemies(float dt) {
    for (auto &e : enemies_) {
        if (!e.alive) continue;
        e.animT += dt;
        if (e.deadT >= 0) {
            e.deadT += dt;
            if (e.deadT > 0.35f) e.alive = false;
            continue;
        }
        if (e.kind == EnemyKind::Bat) {
            e.x = e.anchorX + std::sin(e.animT * 0.8f) * 110.0f;
            e.y = e.baseY + std::sin(e.animT * 3.2f) * 12.0f;
            e.dir = std::cos(e.animT * 0.8f) >= 0 ? 1 : -1;
            continue;
        }
        Body b{e.x, e.y, e.w, e.h, e.vx, 900.0f};
        // Face the way we walk, then probe the ground ahead.
        e.dir = e.vx >= 0 ? 1 : -1;
        float frontX = e.dir > 0 ? e.x + e.w + 3 : e.x - 3;
        float footY = e.y + e.h + 6;
        bool groundAhead = solidAt(frontX, footY) || oneWayAt(frontX, footY);
        bool groundedNow = solidAt(e.x + e.w * 0.5f, e.y + e.h + 2) ||
                           oneWayAt(e.x + e.w * 0.5f, e.y + e.h + 2);
        if (groundedNow && !groundAhead) {
            e.vx = -e.vx;
            b.vx = e.vx;
        }
        float velBefore = b.vx;
        moveBody(b, dt);
        if (velBefore != 0 && b.vx == 0) {
            e.vx = -velBefore;
        } else {
            e.vx = b.vx;
        }
        e.x = b.x; e.y = b.y;
    }
}

void Game::updateParticles(float dt) {
    for (auto &p : particles_) {
        p.life -= dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.vy += 260 * dt;
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                     [](const Particle &p) { return p.life <= 0; }),
                     particles_.end());
}

void Game::burst(float x, float y, int n, uint32_t color, float speed) {
    for (int i = 0; i < n; ++i) {
        float a = static_cast<float>((i * 37) % 360) * 3.14159f / 180.0f;
        float sp = speed * (0.35f + 0.65f * ((i * 53) % 100) / 100.0f);
        particles_.push_back(Particle{x, y, std::cos(a) * sp,
                                      std::sin(a) * sp - speed * 0.35f,
                                      0.45f + (i % 4) * 0.09f, 0.7f, color, 4.0f});
    }
}

void Game::update(float dtSeconds) {
    if (dtSeconds <= 0) return;
    float dt = std::min(dtSeconds, 0.05f);
    time_ += dt;

    if (state_ == State::Menu) {
        // Ambient world: enemies patrol, the hero waits at the start.
        player_.vx = 0;
        player_.vy = std::min(kMaxFall, player_.vy + kGravity * dt);
        grounded_ = moveBody(player_, dt);
        updateEnemies(dt);
        updateParticles(dt);
        cameraX_ = 0;
    } else if (state_ == State::Playing) {
        updatePlayer(dt);
        updateEnemies(dt);
        updateParticles(dt);

        // Enemy contact (only while playing).
        if (state_ == State::Playing) {
            for (auto &e : enemies_) {
                if (!e.alive || e.deadT >= 0) continue;
                if (!overlaps(player_.x, player_.y, player_.w, player_.h,
                              e.x, e.y, e.w, e.h)) continue;
                bool stomping = player_.vy > 60 &&
                                (player_.y + player_.h) - e.y < 20;
                if (stomping) {
                    e.hp--;
                    player_.vy = (buttons_ & kBtnJump) ? -620 : -430;
                    grounded_ = false;
                    pushSound(SoundEvent::Stomp);
                    if (e.hp <= 0) {
                        e.deadT = 0;
                        score_ += e.kind == EnemyKind::Robot ? 200 : 100;
                        burst(e.x + e.w * 0.5f, e.y + e.h * 0.5f, 12,
                              0xFFFFB84D, 160);
                    } else {
                        e.dir = -e.dir;
                        e.vx = -e.vx;
                        burst(e.x + e.w * 0.5f, e.y, 6, 0xFFFFFFFF, 110);
                    }
                } else if (invulnT_ <= 0) {
                    lives_--;
                    pushSound(SoundEvent::Hurt);
                    burst(player_.x + player_.w * 0.5f,
                          player_.y + player_.h * 0.5f, 14, 0xFFFF6B6B, 200);
                    if (lives_ <= 0) {
                        state_ = State::GameOver;
                        pushSound(SoundEvent::GameOver);
                    } else {
                        invulnT_ = 1.6f;
                        hurtLockT_ = 0.3f;
                        player_.vy = -280;
                        player_.vx = (player_.x + player_.w * 0.5f <
                                      e.x + e.w * 0.5f) ? -210 : 210;
                    }
                }
            }
        }

        float target = player_.x + player_.w * 0.5f - renderW_ * 0.5f +
                       facing_ * 36.0f;
        cameraX_ += (target - cameraX_) * std::min(1.0f, dt * 7.0f);
        cameraX_ = clampf(cameraX_, 0, kCols * kTile - renderW_);
    } else if (state_ == State::Win) {
        winT_ += dt;
        updateEnemies(dt);
        updateParticles(dt);
        if (winT_ > 0.2f && (static_cast<int>(winT_ * 10) % 2 == 0)) {
            burst(doorX_ + 18 + ((static_cast<int>(winT_ * 37) % 5) - 2) * 22,
                  doorY_ + 30, 6, 0xFFFFD94D, 130);
        }
    } else {  // GameOver
        updateParticles(dt);
    }

    prevButtons_ = buttons_;
}

// ---------------------------------------------------------------- drawing

void Game::blendPx(uint32_t *p, int w, int h, int x, int y, uint32_t c) {
    if (x < 0 || x >= w || y < 0 || y >= h) return;
    uint32_t a = (c >> 24) & 0xFF;
    if (a == 0xFF) { p[y * w + x] = c; return; }
    if (a == 0) return;
    uint32_t d = p[y * w + x];
    float t = a / 255.0f;
    int r = static_cast<int>(((c >> 16) & 0xFF) * t + ((d >> 16) & 0xFF) * (1 - t));
    int g = static_cast<int>(((c >> 8) & 0xFF) * t + ((d >> 8) & 0xFF) * (1 - t));
    int b = static_cast<int>((c & 0xFF) * t + (d & 0xFF) * (1 - t));
    p[y * w + x] = argb(r, g, b);
}

void Game::fillRect(uint32_t *p, int w, int h, float x, float y,
                    float rw, float rh, uint32_t argbv, float alpha) {
    uint32_t a = static_cast<uint32_t>(clampf(alpha, 0.0f, 1.0f) * 255.0f);
    uint32_t c = (argbv & 0x00FFFFFFu) | (a << 24);
    int x0 = std::max(0, static_cast<int>(std::floor(x)));
    int y0 = std::max(0, static_cast<int>(std::floor(y)));
    int x1 = std::min(w, static_cast<int>(std::ceil(x + rw)));
    int y1 = std::min(h, static_cast<int>(std::ceil(y + rh)));
    for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx) blendPx(p, w, h, xx, yy, c);
}

void Game::fillCircle(uint32_t *p, int w, int h, float cx, float cy,
                      float r, uint32_t argbv, float alpha) {
    uint32_t a = static_cast<uint32_t>(clampf(alpha, 0.0f, 1.0f) * 255.0f);
    uint32_t c = (argbv & 0x00FFFFFFu) | (a << 24);
    int x0 = std::max(0, static_cast<int>(std::floor(cx - r)));
    int x1 = std::min(w, static_cast<int>(std::ceil(cx + r)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - r)));
    int y1 = std::min(h, static_cast<int>(std::ceil(cy + r)));
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
            float dx = xx - cx, dy = yy - cy;
            if (dx * dx + dy * dy <= r * r) blendPx(p, w, h, xx, yy, c);
        }
    }
}

void Game::drawTile(uint32_t *p, int wdt, int hgt, const Atlas &at, int idx,
                    float dx, float dy, float dw, float dh, bool flip,
                    float alpha) const {
    if (!at.loaded() || dw <= 0 || dh <= 0) {
        // Fallback solid block if the atlas failed to load.
        fillRect(p, wdt, hgt, dx, dy, dw, dh,
                 argb(150 + (idx % 5) * 18, 130, 170), alpha * 0.9f);
        return;
    }
    int col = idx % at.cols;
    int row = idx / at.cols;
    int sx = col * (at.tile + 1);
    int sy = row * (at.tile + 1);
    int x0 = std::max(0, static_cast<int>(std::floor(dx)));
    int y0 = std::max(0, static_cast<int>(std::floor(dy)));
    int x1 = std::min(wdt, static_cast<int>(std::ceil(dx + dw)));
    int y1 = std::min(hgt, static_cast<int>(std::ceil(dy + dh)));
    uint32_t aMul = static_cast<uint32_t>(clampf(alpha, 0.0f, 1.0f) * 255.0f);
    for (int yy = y0; yy < y1; ++yy) {
        int srcY = sy + static_cast<int>((yy - dy) * at.tile / dh);
        if (srcY < sy || srcY >= sy + at.tile || srcY >= at.h) continue;
        for (int xx = x0; xx < x1; ++xx) {
            float fx = (xx - dx) / dw;
            int srcX = flip ? sx + static_cast<int>((1.0f - fx) * at.tile)
                            : sx + static_cast<int>(fx * at.tile);
            if (srcX < sx || srcX >= sx + at.tile || srcX >= at.w) continue;
            uint32_t c = at.px[static_cast<size_t>(srcY) * at.w + srcX];
            uint32_t a = ((c >> 24) & 0xFF) * aMul / 255;
            if (a == 0) continue;
            blendPx(p, wdt, hgt, xx, yy, (c & 0x00FFFFFFu) | (a << 24));
        }
    }
}

void Game::drawSky(uint32_t *p, int w, int h) const {
    uint32_t top = argb(105, 190, 232);
    uint32_t bottom = argb(222, 246, 240);
    const int band = 9;
    for (int y = 0; y < h; y += band) {
        float t = static_cast<float>(y) / std::max(1, h);
        fillRect(p, w, h, 0, static_cast<float>(y), static_cast<float>(w),
                 band + 1.0f, lerpColor(top, bottom, t), 1.0f);
    }
    // Sun with a soft halo.
    fillCircle(p, w, h, w - 118.0f, 82.0f, 52.0f, argb(255, 230, 130), 0.22f);
    fillCircle(p, w, h, w - 118.0f, 82.0f, 34.0f, argb(255, 214, 80), 0.95f);
}

void Game::drawBackground(uint32_t *p, int w, int h) const {
    float groundTopY = 13.0f * kTile;
    // Far mountains: soft parallax triangles filling the big sky.
    {
        const float spacing = 430.0f;
        const float peakYs[4] = {238.0f, 168.0f, 272.0f, 198.0f};
        float mp = cameraX_ * 0.22f;
        int firstM = static_cast<int>(std::floor(mp / spacing));
        for (int i = -1; i < w / static_cast<int>(spacing) + 3; ++i) {
            int idx = ((firstM + i) % 4 + 4) % 4;
            float peakY = peakYs[idx];
            float cx = (firstM + i) * spacing - mp + 190.0f + idx * 24.0f;
            float halfBase = 330.0f;
            for (float y = peakY; y < groundTopY; y += 3.0f) {
                float t = (y - peakY) / (groundTopY - peakY);
                float halfW = halfBase * t;
                uint32_t col = (t < 0.16f) ? argb(246, 252, 252)
                                           : argb(148, 190, 218);
                float alpha = (t < 0.16f) ? 0.85f : 0.5f;
                fillRect(p, w, h, cx - halfW, y, halfW * 2, 3.0f, col, alpha);
            }
        }
    }

    // Far hills: the four meadow background tiles repeated with parallax.
    const int pattern[4] = {bg::kHills0, bg::kHills1, bg::kHills2, bg::kHills3};
    const float tilePx = 96.0f;
    float parallax = cameraX_ * 0.35f;
    int first = static_cast<int>(std::floor(parallax / tilePx));
    float offset = parallax - first * tilePx;
    float groundTop = groundTopY;
    for (int i = 0; i < w / static_cast<int>(tilePx) + 2; ++i) {
        int idx = pattern[((first + i) % 4 + 4) % 4];
        drawTile(p, w, h, bg_, idx, i * tilePx - offset, groundTop - tilePx,
                 tilePx, tilePx, false, 1.0f);
    }
    // Tone the pale hills strip down a touch so it sits behind the action.
    fillRect(p, w, h, 0, groundTop - tilePx, static_cast<float>(w), tilePx,
             argb(150, 210, 225), 0.16f);
    // Drifting puffy clouds drawn from overlapping circles.
    for (int i = 0; i < 9; ++i) {
        float span = w + 300.0f;
        float cx = std::fmod(i * 389.0f - cameraX_ * 0.16f - time_ * 7.0f + span * 4,
                             span) - 150.0f;
        float cy = 40.0f + (i * 53) % 118;
        uint32_t white = argb(252, 254, 255);
        fillCircle(p, w, h, cx, cy + 10, 19, white, 0.95f);
        fillCircle(p, w, h, cx + 26, cy, 27, white, 0.95f);
        fillCircle(p, w, h, cx + 56, cy + 8, 21, white, 0.95f);
        fillCircle(p, w, h, cx + 80, cy + 14, 14, white, 0.95f);
        fillRect(p, w, h, cx - 14, cy + 8, 104, 15, white, 0.95f);
        fillRect(p, w, h, cx - 8, cy + 20, 92, 6, argb(190, 220, 235), 0.5f);
    }
}

void Game::render(uint32_t *pixels, int width, int height) {
    if (pixels == nullptr || width <= 0 || height <= 0) return;
    drawSky(pixels, width, height);
    drawBackground(pixels, width, height);
    float cam = cameraX_;

    // Terrain tiles.
    int tx0 = std::max(0, static_cast<int>(std::floor(cam / kTile)));
    int tx1 = std::min(kCols - 1, tx0 + width / kTile + 2);
    for (int ty = 0; ty < kRows; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            int t = tileAt(tx, ty);
            if (t < 0) continue;
            drawTile(pixels, width, height, tiles_, t,
                     tx * kTile - cam, ty * kTile,
                     static_cast<float>(kTile), static_cast<float>(kTile),
                     false, 1.0f);
        }
    }

    // Ground decorations (sprouts, pines, signs...).
    for (const auto &d : decor_) {
        if (d.x + d.w < cam - 40 || d.x > cam + width + 40) continue;
        drawTile(pixels, width, height, tiles_, d.atlasTile, d.x - cam, d.y,
                 static_cast<float>(d.w), static_cast<float>(d.h), false, 1.0f);
    }

    // Checkpoint flag pole at tile 90.
    {
        float baseY = 13.0f * kTile;
        float px = checkpointX_ - cam;
        if (px > -80 && px < width + 80) {
            fillRect(pixels, width, height, px, baseY - 112, 6, 112,
                     argb(140, 96, 60), 1.0f);
            uint32_t flag = checkpointDone_ ? argb(70, 200, 120)
                                            : argb(255, 140, 60);
            for (int i = 0; i < 22; ++i) {
                fillRect(pixels, width, height, px + 6,
                         baseY - 112 + i * 0.75f, 30 - i, 1.0f, flag, 1.0f);
            }
            fillRect(pixels, width, height, px - 2, baseY - 118, 10, 10,
                     argb(255, 210, 90), 1.0f);
        }
    }

    // Goal door.
    {
        float dx = doorX_ - cam;
        if (dx > -120 && dx < width + 120) {
            float pulse = 0.10f + 0.06f * (0.5f + 0.5f * std::sin(time_ * 3.0f));
            fillRect(pixels, width, height, dx - 10, doorY_ - 16,
                     kTile + 20, 3 * kTile + 16, argb(255, 220, 110), pulse);
            drawTile(pixels, width, height, tiles_, tile::kDoorTop, dx, doorY_,
                     kTile, kTile, false, 1.0f);
            drawTile(pixels, width, height, tiles_, tile::kDoorMid, dx,
                     doorY_ + kTile, kTile, kTile, false, 1.0f);
            drawTile(pixels, width, height, tiles_, tile::kDoorBot, dx,
                     doorY_ + 2 * kTile, kTile, kTile, false, 1.0f);
        }
    }

    // Pickups.
    for (const auto &pk : pickups_) {
        if (pk.taken) continue;
        float sx = pk.x - cam;
        if (sx < -60 || sx > width + 60) continue;
        if (pk.kind == 0) {
            float spin = 0.62f + 0.38f * std::cos(time_ * 4.0f + pk.phase);
            float dw = 26 * spin;
            drawTile(pixels, width, height, tiles_, tile::kCoin,
                     sx + (26 - dw) * 0.5f, pk.y + std::sin(time_ * 2 + pk.phase) * 2,
                     dw, 26, false, 1.0f);
        } else if (pk.kind == 1) {
            drawTile(pixels, width, height, tiles_, tile::kGem, sx - 4,
                     pk.y + std::sin(time_ * 2.4f + pk.phase) * 4, 42, 42,
                     false, 1.0f);
        } else {
            float s = 32 + 3 * std::sin(time_ * 4.0f + pk.phase);
            drawTile(pixels, width, height, tiles_, tile::kHeart,
                     sx + (32 - s) * 0.5f, pk.y, s, s, false, 1.0f);
        }
    }

    // Enemies.
    for (const auto &e : enemies_) {
        float sx = e.x - cam;
        if (!e.alive || sx < -90 || sx > width + 90) continue;
        float alpha = 1.0f;
        float squash = 1.0f;
        if (e.deadT >= 0) {
            squash = std::max(0.18f, 1.0f - e.deadT * 2.6f);
            alpha = std::max(0.0f, 1.0f - e.deadT * 1.4f);
        }
        if (e.kind == EnemyKind::Walker) {
            int frame = (static_cast<int>(e.animT * 4) % 2 == 0)
                            ? chr::kWalkerA : chr::kWalkerB;
            float dw = 42, dh = 42 * squash;
            drawTile(pixels, width, height, chars_, frame,
                     sx - 6, e.y + e.h - dh, dw, dh, e.dir < 0, alpha);
        } else if (e.kind == EnemyKind::Robot) {
            int frames[3] = {chr::kRobotA, chr::kRobotB, chr::kRobotC};
            int frame = frames[static_cast<int>(e.animT * 5) % 3];
            float dw = 48, dh = 48 * squash;
            drawTile(pixels, width, height, chars_, frame,
                     sx - 8, e.y + e.h - dh, dw, dh, e.dir < 0, alpha);
        } else {
            int frames[4] = {chr::kBatA, chr::kBatB, chr::kBatC, chr::kBatB};
            int frame = frames[static_cast<int>(e.animT * 9) % 4];
            float dw = 44, dh = 42 * squash;
            drawTile(pixels, width, height, chars_, frame,
                     sx - 7, e.y + e.h - dh - 4, dw, dh, e.dir < 0, alpha);
        }
    }

    // Player.
    {
        bool blink = invulnT_ > 0 && (static_cast<int>(time_ * 14) % 2 == 0);
        float alpha = blink ? 0.35f : 1.0f;
        int frame;
        if (!grounded_) frame = chr::kPlayerRun;
        else if (std::abs(player_.vx) > 12)
            frame = (static_cast<int>(animT_ * 9) % 2 == 0) ? chr::kPlayerIdle
                                                            : chr::kPlayerRun;
        else frame = chr::kPlayerIdle;
        float bob = (state_ == State::Menu)
                        ? std::sin(time_ * 2.2f) * 2.0f : 0.0f;
        // Soft shadow blob on the surface below (helps landing reads).
        {
            float cx = player_.x + player_.w * 0.5f;
            float surfY = -1;
            for (float py = player_.y + player_.h; py < renderH_ + 40; py += 6) {
                if (solidAt(cx, py) || oneWayAt(cx, py)) {
                    surfY = std::floor(py / kTile) * kTile;
                    break;
                }
            }
            if (surfY >= 0) {
                fillRect(pixels, width, height, player_.x - cam + 1,
                         surfY - 1, player_.w - 2, 5, argb(20, 40, 30), 0.22f);
            }
        }
        // The alien artwork reads as facing left when unflipped
        // (helmet highlight / mouth offset), so flip when moving right.
        drawTile(pixels, width, height, chars_, frame,
                 player_.x - cam - 11, player_.y - 8 + bob, 48, 48,
                 facing_ > 0, alpha);
    }

    // Particles (screen-space).
    for (const auto &pt : particles_) {
        float a = clampf(pt.life / pt.maxLife, 0.0f, 1.0f);
        fillRect(pixels, width, height, pt.x - cam - pt.size * 0.5f,
                 pt.y - pt.size * 0.5f, pt.size * 3, pt.size * 3, pt.color, a);
    }
}
}  // namespace pixelpeak
