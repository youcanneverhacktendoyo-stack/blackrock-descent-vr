#include "game.h"
#include <android/log.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <sys/stat.h>
#include <sys/system_properties.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockGame", __VA_ARGS__)

namespace {
constexpr float kGravity = 9.81f;
float approach(float v, float target, float rate, float dt) {
    return v + (target - v) * (1.0f - std::exp(-rate * dt));
}
}  // namespace

bool Game::init(const Assets& assets, const char* internalDataPath) {
    if (!track.load(assets)) return false;
    track.startS = 3.0f;
    dataPath_ = internalDataPath ? internalDataPath : "";
    char ap[PROP_VALUE_MAX] = {};
    if (__system_property_get("debug.mtb.autopilot", ap) > 0 && ap[0] == '1') {
        autopilot_ = true;
        LOGI("Autopilot enabled");
    }
    loadBest();
    loadSettings();
    loadProgress();
    bike.s = track.startS;
    bike.lat = 0;
    bike.speed = 0;
    bike.grounded = true;
    bike.worldY = track.surfaceHeight(bike.s, 0);
    for (auto& o : track.obstacles) {
        float best = 1e18f;
        for (auto& smp : track.samples) {
            float dx = smp.pos.x - o.pos.x;
            float dz = smp.pos.z - o.pos.z;
            float d = dx * dx + dz * dz;
            if (d < best) { best = d; o.s = smp.s; }
        }
    }
    std::sort(track.obstacles.begin(), track.obstacles.end(),
              [](const Obstacle& a, const Obstacle& b) { return a.s < b.s; });
    updateBikeTransform(0, 0);
    LOGI("Game init: best %.2f, obstacles %zu, comfort=%d lean=%d",
         race.bestTime, track.obstacles.size(), race.comfortLevel, race.headLeanEnabled ? 1 : 0);
    return true;
}

void Game::loadBest() {
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/best.txt";
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    float v = 0;
    if (fscanf(f, "%f", &v) == 1) {
        race.bestTime = v;
        race.stageBestTime[0] = v;
    }
    for (int i = 0; i < 4; ++i) {
        float sp = 0;
        if (fscanf(f, "%f", &sp) == 1) race.bestSplit[i] = sp;
    }
    for (int i = 0; i < RaceState::kNumStages; ++i) {
        float sb = 0;
        if (fscanf(f, "%f", &sb) == 1 && sb > 0.0f) race.stageBestTime[i] = sb;
    }
    fclose(f);
}

void Game::saveBest() {
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/best.txt";
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    fprintf(f, "%.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
            race.stageBestTime[0], race.bestSplit[0], race.bestSplit[1],
            race.bestSplit[2], race.bestSplit[3],
            race.stageBestTime[0], race.stageBestTime[1],
            race.stageBestTime[2], race.stageBestTime[3], race.stageBestTime[4]);
    fclose(f);
}

void Game::loadProgress() {
    race.unlockedStagesMask = 1u;
    race.unlockedBikesMask = 1u;
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/progress.txt";
    FILE* f = fopen(path.c_str(), "r");
    if (f) {
        int pts = 0, runs = 0;
        unsigned int sm = 1, bm = 1;
        if (fscanf(f, "%d %d %u %u", &pts, &runs, &sm, &bm) >= 2) {
            race.careerPoints = std::max(0, pts);
            race.totalRuns = std::max(0, runs);
            race.unlockedStagesMask = sm | 1u;
            race.unlockedBikesMask = bm | 1u;
        }
        fclose(f);
    }
    for (int i = 0; i < RaceState::kNumStages; ++i) {
        if (race.careerPoints >= stageUnlockCost(i)) race.unlockedStagesMask |= (1u << i);
    }
    for (int i = 0; i < RaceState::kNumBikes; ++i) {
        if (race.careerPoints >= bikeUnlockCost(i)) race.unlockedBikesMask |= (1u << i);
    }
}

void Game::saveProgress() {
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/progress.txt";
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    fprintf(f, "%d %d %u %u\n",
            race.careerPoints, race.totalRuns,
            race.unlockedStagesMask, race.unlockedBikesMask);
    fclose(f);
}

void Game::loadSettings() {
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/settings.txt";
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    int comf = 1, lean = 1;
    if (fscanf(f, "%d %d", &comf, &lean) == 2) {
        race.comfortLevel = std::max(0, std::min(2, comf));
        race.headLeanEnabled = (lean != 0);
    }
    fclose(f);
}

void Game::saveSettings() {
    if (dataPath_.empty()) return;
    std::string path = dataPath_ + "/settings.txt";
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    fprintf(f, "%d %d\n", race.comfortLevel, race.headLeanEnabled ? 1 : 0);
    fclose(f);
}

void Game::pushCallout(const std::string& text, const Vec4& color, float duration) {
    race.calloutText = text;
    race.calloutColor = color;
    race.calloutTimer = duration;
}

void Game::pushHaptic(int hand, float amp, float dur) {
    if (hand < 0 || hand > 1) return;
    if (amp > race.haptic[hand].amp) {
        race.haptic[hand].amp = clampf(amp, 0.0f, 1.0f);
        race.haptic[hand].dur = std::max(race.haptic[hand].dur, dur);
    }
}

void Game::scanUpcomingFeature() {
    race.upcomingFeature = 0;
    race.upcomingDist = 0;
    const float lookMin = 14.0f;
    const float lookMax = 55.0f;
    for (float d = lookMin; d <= lookMax; d += 3.0f) {
        auto smp = track.sample(bike.s + d);
        uint32_t f = smp.flags & (TRK_JUMP | TRK_LIP | TRK_ROCK | TRK_WALL | TRK_BRIDGE | TRK_LOGDROP);
        if (f != 0) {
            race.upcomingFeature = f;
            race.upcomingDist = d;
            return;
        }
    }
}

int Game::stageUnlockCost(int idx) const {
    constexpr int kCosts[RaceState::kNumStages] = {0, 800, 1800, 3000, 4500};
    return kCosts[std::max(0, std::min(RaceState::kNumStages - 1, idx))];
}

int Game::bikeUnlockCost(int idx) const {
    constexpr int kCosts[RaceState::kNumBikes] = {0, 600, 1400, 2400, 3600, 5200};
    return kCosts[std::max(0, std::min(RaceState::kNumBikes - 1, idx))];
}

bool Game::isStageUnlocked(int idx) const {
    if (idx < 0 || idx >= RaceState::kNumStages) return false;
    return (race.unlockedStagesMask & (1u << idx)) != 0 || race.careerPoints >= stageUnlockCost(idx);
}

bool Game::isBikeUnlocked(int idx) const {
    if (idx < 0 || idx >= RaceState::kNumBikes) return false;
    return (race.unlockedBikesMask & (1u << idx)) != 0 || race.careerPoints >= bikeUnlockCost(idx);
}

int Game::nextUnlockPoints() const {
    int best = 0;
    for (int i = 0; i < RaceState::kNumStages; ++i) {
        if (!isStageUnlocked(i)) {
            int c = stageUnlockCost(i);
            if (best == 0 || c < best) best = c;
        }
    }
    for (int i = 0; i < RaceState::kNumBikes; ++i) {
        if (!isBikeUnlocked(i)) {
            int c = bikeUnlockCost(i);
            if (best == 0 || c < best) best = c;
        }
    }
    return best;
}

float Game::stageStartS() const {
    switch (race.stageIndex) {
        case 1: return 460.0f;
        case 2: return 1000.0f;
        case 3: return 1480.0f;
        case 4: return track.startS;
        default: return track.startS;
    }
}

float Game::stageEndS() const {
    switch (race.stageIndex) {
        case 1: return 1020.0f;
        case 2: return 1500.0f;
        default: return track.finishS;
    }
}

float Game::currentBestTime() const {
    return race.stageBestTime[std::max(0, std::min(RaceState::kNumStages - 1, race.stageIndex))];
}

const char* Game::bikeName() const {
    switch (race.bikeIndex) {
        case 1: return "DH CARBON (FAST)";
        case 2: return "SLOPE TRICK (AIR)";
        case 3: return "TRAIL E-MTB (TORQUE)";
        case 4: return "GLACIER TITAN (ARMOR)";
        case 5: return "APEX PROTOTYPE (PRO)";
        default: return "ENDURO PRO (BALANCED)";
    }
}

const char* Game::stageName() const {
    switch (race.stageIndex) {
        case 1: return "2. PINE FOREST (560M)";
        case 2: return "3. RED-ROCK CANYON (500M)";
        case 3: return "4. MISTY CREEK (370M)";
        case 4: return "5. AURORA NIGHT (1.9KM)";
        default: return "1. ALPINE SUMMIT (1.9KM)";
    }
}

void Game::setStage(int idx) {
    race.stageIndex = ((idx % RaceState::kNumStages) + RaceState::kNumStages) % RaceState::kNumStages;
    race.bestTime = currentBestTime();
    bike.s = stageStartS();
    bike.lat = 0;
    bike.speed = 0;
    bike.worldY = track.surfaceHeight(bike.s, 0);
    bike.biome = (race.stageIndex >= 4) ? 0 : race.stageIndex;
    race.audioEvents |= AE_UI_CLICK;
    pushHaptic(0, 0.18f, 0.04f);
    pushHaptic(1, 0.18f, 0.04f);
}

void Game::startRun(const XrInput& input) {
    (void)input;
    race.phase = RacePhase::Countdown;
    race.countdown = 3.6f;
    race.elapsed = 0;
    race.nextCp = 0;
    race.lastCp = -1;
    race.medal = 0;
    race.newBest = false;
    race.hasSplitDelta = false;
    race.splitDelta = 0;
    race.splitPopup = 0;
    race.crashTimer = 0;
    race.respawnTimer = 0;
    race.checkpointFlash = 0;
    race.finishFlash = 0;
    race.gateDrop = 0;
    race.needsRecenter = true;
    race.calloutTimer = 0;
    race.nearMissCount = 0;
    race.cleanLandings = 0;
    race.flowScore = 0;
    race.flowCombo = 1;
    race.comboTimer = 0.0f;
    race.crashCount = 0;
    race.runBasePts = 0;
    race.runTimePts = 0;
    race.runStylePts = 0;
    race.runCleanPts = 0;
    race.runTotalPts = 0;
    race.runRank = 'C';
    race.justUnlockedText.clear();
    race.maxSpeedKmh = 0;
    race.upcomingFeature = 0;
    prevCountdownInt_ = 99;
    nearMissCooldown_ = 0;
    glanceCooldown_ = 0;
    rockBounceCooldown_ = 0;
    bike.s = stageStartS();
    while (race.nextCp < (int)track.checkpoints.size() &&
           track.checkpoints[race.nextCp] <= bike.s + 5.0f) {
        race.nextCp++;
    }
    bike.lat = 0;
    bike.speed = 0;
    bike.vy = 0;
    bike.grounded = true;
    bike.crashed = false;
    bike.pedaling = false;
    bike.worldY = track.surfaceHeight(bike.s, 0);
    bike.forkComp = 0;
    bike.steer = 0;
    bike.lean = 0;
    bike.adrenaline = 0.35f;
    bike.boostTimer = 0;
    bike.wheelAngVel = 0;
    bike.skid = 0;
    bike.biome = (race.stageIndex >= 4) ? 0 : race.stageIndex;
    bike.inWater = false;
    bike.airTime = 0;
    bike.lastAirTime = 0;
    bike.offTrackWarn = 0;
    bike.impactFlash = 0;
    bike.surfaceFlags = 0;
    pushHaptic(0, 0.30f, 0.08f);
    pushHaptic(1, 0.30f, 0.08f);
}

void Game::respawn(bool manual) {
    float rs = (race.lastCp >= 0 && track.checkpoints[race.lastCp] > stageStartS())
                   ? track.checkpoints[race.lastCp]
                   : stageStartS();
    bike.s = rs;
    bike.lat = 0;
    bike.speed = manual ? 5.0f : 3.5f;
    bike.vy = 0;
    bike.grounded = true;
    bike.crashed = false;
    bike.worldY = track.surfaceHeight(bike.s, 0);
    bike.steer = 0;
    bike.lean = 0;
    bike.forkComp = 0;
    bike.airTime = 0;
    bike.boostTimer = 0;
    bike.offTrackWarn = 0;
    bike.impactFlash = 0;
    race.phase = RacePhase::Racing;
    race.crashTimer = 0;
    race.respawnTimer = 0;
    if (manual) race.elapsed += 2.0f;
    pushHaptic(0, 0.25f, 0.08f);
    pushHaptic(1, 0.25f, 0.08f);
    LOGI("Respawn at %.1f (cp %d)", bike.s, race.lastCp);
}

void Game::finishRun() {
    if (race.phase == RacePhase::Finished) return;
    race.phase = RacePhase::Finished;
    race.finishTime = race.elapsed;
    race.finishFlash = 1.0f;
    int si = std::max(0, std::min(RaceState::kNumStages - 1, race.stageIndex));
    float curBest = race.stageBestTime[si];
    race.newBest = (curBest <= 0 || race.finishTime < curBest);
    if (race.newBest) {
        race.stageBestTime[si] = race.finishTime;
        race.bestTime = race.finishTime;
        if (si == 0 || si == 4) {
            for (int i = 0; i < 4; ++i) {
                if (race.split[i] > 0) race.bestSplit[i] = race.split[i];
            }
        }
        saveBest();
    }
    constexpr float kGold[RaceState::kNumStages]   = {112.0f, 36.0f, 34.0f, 26.0f, 110.0f};
    constexpr float kSilver[RaceState::kNumStages] = {125.0f, 44.0f, 42.0f, 33.0f, 124.0f};
    constexpr float kBronze[RaceState::kNumStages] = {145.0f, 54.0f, 52.0f, 42.0f, 144.0f};
    if (race.finishTime <= kGold[si]) race.medal = 3;
    else if (race.finishTime <= kSilver[si]) race.medal = 2;
    else if (race.finishTime <= kBronze[si]) race.medal = 1;

    constexpr int kBasePts[RaceState::kNumStages] = {1000, 500, 600, 700, 1400};
    constexpr int kMedalPts[4] = {120, 280, 520, 850};
    race.runBasePts = kBasePts[si];
    int parBonus = (race.finishTime < kBronze[si]) ? (int)((kBronze[si] - race.finishTime) * 12.0f) : 0;
    race.runTimePts = kMedalPts[race.medal] + std::min(600, std::max(0, parBonus));
    int speedPts = (race.maxSpeedKmh > 70.0f) ? (int)((race.maxSpeedKmh - 70.0f) * 8.0f) : 0;
    race.runStylePts = std::min(1200, (race.flowScore / 8) + race.cleanLandings * 45 + race.nearMissCount * 65 + speedPts);
    race.runCleanPts = (race.crashCount == 0) ? 450 : 0;
    race.runTotalPts = race.runBasePts + race.runTimePts + race.runStylePts + race.runCleanPts;

    if (race.medal == 3 && race.crashCount == 0) race.runRank = 'S';
    else if (race.medal >= 2 && race.crashCount <= 1) race.runRank = 'A';
    else if (race.medal >= 1) race.runRank = 'B';
    else race.runRank = 'C';

    uint32_t prevStages = race.unlockedStagesMask;
    uint32_t prevBikes = race.unlockedBikesMask;
    race.careerPoints += race.runTotalPts;
    race.totalRuns++;

    std::string unlocked;
    const char* kStageShort[RaceState::kNumStages] = {"ALPINE", "PINE FOREST", "RED-ROCK CANYON", "MISTY CREEK", "AURORA NIGHT"};
    const char* kBikeShort[RaceState::kNumBikes]   = {"ENDURO PRO", "DH CARBON", "SLOPE TRICK", "TRAIL E-MTB", "GLACIER TITAN", "APEX PROTOTYPE"};
    for (int i = 0; i < RaceState::kNumStages; ++i) {
        if (race.careerPoints >= stageUnlockCost(i)) {
            race.unlockedStagesMask |= (1u << i);
            if (!(prevStages & (1u << i))) {
                if (!unlocked.empty()) unlocked += " & ";
                unlocked += kStageShort[i];
            }
        }
    }
    for (int i = 0; i < RaceState::kNumBikes; ++i) {
        if (race.careerPoints >= bikeUnlockCost(i)) {
            race.unlockedBikesMask |= (1u << i);
            if (!(prevBikes & (1u << i))) {
                if (!unlocked.empty()) unlocked += " & ";
                unlocked += kBikeShort[i];
            }
        }
    }
    if (!unlocked.empty()) {
        race.justUnlockedText = "UNLOCKED: " + unlocked + "!";
        race.audioEvents |= AE_UNLOCK;
    }
    saveProgress();

    pushHaptic(0, 0.65f, 0.25f);
    pushHaptic(1, 0.65f, 0.25f);
    LOGI("FINISH %.2f medal %d rank %c pts +%d total %d",
         race.finishTime, race.medal, race.runRank, race.runTotalPts, race.careerPoints);
}

const char* Game::medalName() const {
    switch (race.medal) {
        case 3: return "GOLD";
        case 2: return "SILVER";
        case 1: return "BRONZE";
        default: return "FINISHER";
    }
}

const char* Game::comfortName() const {
    switch (race.comfortLevel) {
        case 0: return "LOW";
        case 2: return "HIGH";
        default: return "MED";
    }
}

const char* Game::upcomingFeatureName() const {
    if (race.upcomingFeature & (TRK_JUMP | TRK_LIP)) return "JUMP AHEAD";
    if (race.upcomingFeature & TRK_WALL) return "WALLRIDE";
    if (race.upcomingFeature & TRK_BRIDGE) return "WOOD BRIDGE";
    if (race.upcomingFeature & TRK_LOGDROP) return "LOG DROP";
    if (race.upcomingFeature & TRK_ROCK) return "ROCK GARDEN";
    return "";
}

float Game::getProgress() const {
    float s0 = stageStartS();
    float s1 = stageEndS();
    float denom = std::max(1.0f, s1 - s0);
    return clampf((bike.s - s0) / denom, 0.0f, 1.0f);
}

void Game::update(float dt, const XrInput& userInput, float headPitch, float headRoll, bool appFocused) {
    dt = clampf(dt, 0.0f, 0.05f);
    (void)headPitch;
    if (!race.headLeanEnabled) headRoll = 0.0f;

    XrInput input = userInput;
    if (autopilot_) {
        input = XrInput{};
        input.stick[0].x = clampf(-bike.lat * 1.1f, -0.75f, 0.75f);
        input.trigger[0] = 0.45f;
        input.trigger[1] = 0.0f;
        if (bike.speed > 18.0f) input.trigger[1] = 0.25f;
        if (bike.adrenaline > 0.65f && bike.grounded) input.squeeze[0] = 0.9f;
        if (race.phase == RacePhase::Menu) input.aPressed[0] = true;
    }

    // ---- Hand Tracking & Eye Gaze Processing (100% controllerless ready!) ----
    bool pinchL = input.hand[0].tracked && input.hand[0].pinchPressed;
    bool pinchR = input.hand[1].tracked && input.hand[1].pinchPressed;
    bool anyPinch = pinchL || pinchR;
    // Only allow deliberate stationary two-hand pinch-hold to open Pause (never while steering/posturing)
    bool bothPinch = input.hand[0].tracked && input.hand[1].tracked &&
                     input.hand[0].pinch > 0.90f && input.hand[1].pinch > 0.90f &&
                     std::fabs(bike.handSteerVis) < 0.15f &&
                     std::fabs(bike.handPostureVis) < 0.22f;
    if (bothPinch) bothPinchHold_ += dt; else bothPinchHold_ = 0.0f;
    bool pinchMenuEdge = (bothPinchHold_ >= 1.20f && bothPinchHold_ - dt < 1.20f);

    float handSteer = 0.0f;
    float handPedal = 0.0f;
    float handBrake = 0.0f;
    bool handBoostReq = false;
    bike.handControlActive = false;
    for (int i = 0; i < 2; ++i) {
        bike.handTracked[i] = input.hand[i].tracked;
        bike.handPinch[i] = input.hand[i].pinch;
        if (input.hand[i].tracked) {
            Vec3 d = input.hand[i].palmPos - input.headPos;
            Vec3 hFwd0 = quatRotate(input.headRot, {0, 0, -1});
            hFwd0.y = 0;
            float hl = std::sqrt(hFwd0.x * hFwd0.x + hFwd0.z * hFwd0.z);
            if (hl > 1e-4f) { hFwd0.x /= hl; hFwd0.z /= hl; } else { hFwd0 = {0, 0, -1}; }
            Vec3 hRight0 = {-hFwd0.z, 0, hFwd0.x};
            bike.handLocalPos[i] = {dot(d, hRight0), d.y, -dot(d, hFwd0)};
        }
    }
    bike.eyeTrackingActive = input.eye.valid;
    race.eyeYawVis = input.eye.valid ? input.eye.relYaw : 0.0f;
    race.eyePitchVis = input.eye.valid ? input.eye.relPitch : 0.0f;

    // Horizontal head basis (yaw-only, world-up Y) so looking down at the trail never falsifies hand height!
    Vec3 hFwd = quatRotate(input.headRot, {0, 0, -1});
    hFwd.y = 0;
    float hLen = std::sqrt(hFwd.x * hFwd.x + hFwd.z * hFwd.z);
    if (hLen > 1e-4f) { hFwd.x /= hLen; hFwd.z /= hLen; } else { hFwd = {0, 0, -1}; }
    Vec3 hRight = {-hFwd.z, 0, hFwd.x};
    auto toHeadLocal = [&](const Vec3& wp) -> Vec3 {
        Vec3 d = wp - input.headPos;
        return {dot(d, hRight), d.y, -dot(d, hFwd)};
    };

    const bool tL = input.hand[0].tracked;
    const bool tR = input.hand[1].tracked;
    if (tL || tR) {
        bike.handControlActive = true;
        Vec3 locL = tL ? toHeadLocal(input.hand[0].palmPos) : Vec3{-0.22f, neutralHandY_, -0.40f};
        Vec3 locR = tR ? toHeadLocal(input.hand[1].palmPos) : Vec3{ 0.22f, neutralHandY_, -0.40f};
        float midX = 0.0f;
        float midY = neutralHandY_;
        float twist = 0.0f;
        if (tL && tR) {
            midX = (locL.x + locR.x) * 0.5f;
            midY = (locL.y + locR.y) * 0.5f;
            // Pushing left hand forward & pulling right hand back also turns right like real handlebars
            twist = (locR.z - locL.z) * 0.35f;
        } else if (tL) {
            midX = locL.x + 0.18f;
            midY = locL.y;
        } else {
            midX = locR.x - 0.18f;
            midY = locR.y;
        }

        // Auto-calibrate neutral riding hand height during Countdown or first detection
        if (!handCalibrated_ || race.phase == RacePhase::Countdown) {
            float clampedY = clampf(midY, -0.56f, -0.08f);
            neutralHandY_ = handCalibrated_ ? approach(neutralHandY_, clampedY, 5.0f, dt) : clampedY;
            handCalibrated_ = true;
        }

        // Steering: both hands shift right -> steer right (+), shift left -> steer left (-)
        float steerRaw = midX + twist * 0.32f;
        if (std::fabs(steerRaw) > 0.015f) {
            float sgn = steerRaw > 0 ? 1.0f : -1.0f;
            handSteer = clampf(sgn * (std::fabs(steerRaw) - 0.015f) / 0.165f, -1.0f, 1.0f);
        }

        // Posture speed control (exact user spec):
        // Raise both hands (dy > 0) -> Accelerate / Sprint Boost
        // Lower both hands (dy < 0) -> Brake / Decelerate
        float dy = midY - neutralHandY_;
        if (dy > 0.026f) {
            handPedal = clampf((dy - 0.026f) / 0.115f, 0.0f, 1.0f);
            if (dy > 0.145f && handBoostCooldown_ <= 0.0f) {
                handBoostReq = true;
            }
        } else if (dy < -0.036f) {
            handBrake = clampf((-dy - 0.036f) / 0.125f, 0.0f, 1.0f);
        }
        bike.handSteerVis = approach(bike.handSteerVis, handSteer, 24.0f, dt);
        bike.handPostureVis = approach(bike.handPostureVis, clampf(dy / 0.15f, -1.0f, 1.0f), 24.0f, dt);
    } else {
        bike.handSteerVis = approach(bike.handSteerVis, 0.0f, 8.0f, dt);
        bike.handPostureVis = approach(bike.handPostureVis, 0.0f, 8.0f, dt);
    }
    if (handBoostCooldown_ > 0.0f) handBoostCooldown_ = std::max(0.0f, handBoostCooldown_ - dt);

    // Eye gaze steering assist (subtle look-where-you-want-to-go cornering flow)
    float eyeSteer = 0.0f;
    if (input.eye.valid && race.headLeanEnabled) {
        if (std::fabs(input.eye.relYaw) > 0.065f) {
            float sgn = input.eye.relYaw > 0 ? 1.0f : -1.0f;
            eyeSteer = clampf(sgn * (std::fabs(input.eye.relYaw) - 0.065f) / 0.42f, -1.0f, 1.0f) * 0.30f;
        }
    }

    bool aPressed = input.aPressed[0] || input.aPressed[1] || anyPinch;
    bool bPressed = input.bPressed[0] || input.bPressed[1];
    bool menuPressed = input.menuPressed[0] || input.menuPressed[1] || pinchMenuEdge;
    float trigL = std::max(input.trigger[0], handPedal);
    float trigR = std::max(input.trigger[1], handBrake);
    float sqL = input.squeeze[0];
    float sqR = input.squeeze[1];
    bool trigEdge = (input.trigger[0] > 0.55f && prevTriggers[0] <= 0.55f) ||
                    (input.trigger[1] > 0.55f && prevTriggers[1] <= 0.55f);
    bool sqEdge = (sqL > 0.55f && prevSqueeze[0] <= 0.55f) ||
                  (sqR > 0.55f && prevSqueeze[1] <= 0.55f) || handBoostReq;
    prevTriggers[0] = input.trigger[0];
    prevTriggers[1] = input.trigger[1];
    prevSqueeze[0] = sqL;
    prevSqueeze[1] = sqR;

    if (race.phase == RacePhase::Menu) {
        if (race.calloutTimer > 0.0f) race.calloutTimer = std::max(0.0f, race.calloutTimer - dt);
        // Eye gaze dwell on center / Start button (1.0s) for effortless hands-free start
        bool gazingStart = input.eye.valid && std::fabs(input.eye.relYaw) < 0.34f &&
                           input.eye.relPitch > -0.38f && input.eye.relPitch < 0.22f;
        if (gazingStart) {
            race.gazeDwell = clampf(race.gazeDwell + dt / 1.0f, 0.0f, 1.0f);
        } else {
            race.gazeDwell = std::max(0.0f, race.gazeDwell - dt * 1.8f);
        }
        bool anyPinchHeld = (input.hand[0].tracked && input.hand[0].pinch > 0.58f) ||
                            (input.hand[1].tracked && input.hand[1].pinch > 0.58f);
        if (anyPinchHeld) menuPinchHold_ += dt; else menuPinchHold_ = 0.0f;
        bool pinchStartHeld = (menuPinchHold_ >= 0.22f);

        if (stageSwitchCooldown_ > 0.0f) stageSwitchCooldown_ = std::max(0.0f, stageSwitchCooldown_ - dt);
        float menuLR = input.stick[0].x + input.stick[1].x;
        if (std::fabs(handSteer) > 0.65f) menuLR = handSteer;
        bool bikeSwitchHand = (bike.handControlActive && std::fabs(bike.handPostureVis) > 0.72f && stageSwitchCooldown_ <= 0.0f);

        // Always prioritize Start (pinch / A / trigger / gaze dwell) before stage/bike switching!
        if (aPressed || trigEdge || pinchStartHeld || race.gazeDwell >= 1.0f) {
            race.gazeDwell = 0.0f;
            menuPinchHold_ = 0.0f;
            if (!isStageUnlocked(race.stageIndex)) {
                char msg[64];
                snprintf(msg, sizeof(msg), "STAGE LOCKED - NEED %d PTS", stageUnlockCost(race.stageIndex));
                pushCallout(msg, {1.0f, 0.38f, 0.22f, 1.0f}, 2.2f);
                race.audioEvents |= AE_UI_CLICK;
                pushHaptic(0, 0.45f, 0.12f);
                stageSwitchCooldown_ = 0.45f;
            } else if (!isBikeUnlocked(race.bikeIndex)) {
                char msg[64];
                snprintf(msg, sizeof(msg), "BIKE LOCKED - NEED %d PTS", bikeUnlockCost(race.bikeIndex));
                pushCallout(msg, {1.0f, 0.38f, 0.22f, 1.0f}, 2.2f);
                race.audioEvents |= AE_UI_CLICK;
                pushHaptic(0, 0.45f, 0.12f);
                stageSwitchCooldown_ = 0.45f;
            } else {
                startRun(input);
            }
        } else if (std::fabs(menuLR) > 0.55f && stageSwitchCooldown_ <= 0.0f) {
            setStage(race.stageIndex + (menuLR > 0 ? 1 : -1));
            stageSwitchCooldown_ = 0.45f;
        } else if (bPressed) {
            setStage(race.stageIndex + 1);
        } else if ((sqEdge && !handBoostReq) || bikeSwitchHand) {
            race.bikeIndex = (race.bikeIndex + 1) % RaceState::kNumBikes;
            stageSwitchCooldown_ = 0.48f;
            race.audioEvents |= AE_UI_CLICK;
            pushHaptic(0, 0.25f, 0.06f);
        }
        updateBikeTransform(0, 0);
        return;
    }

    if (race.phase == RacePhase::Paused) {
        if (std::fabs(handSteer) > 0.72f) handNavHold_ += dt; else handNavHold_ = 0.0f;
        bool handRestart = (handSteer < -0.72f && handNavHold_ >= 0.55f);
        bool handMenu = (handSteer > 0.72f && handNavHold_ >= 0.55f);
        if (aPressed || trigEdge) {
            handNavHold_ = 0.0f;
            race.phase = RacePhase::Racing;
            race.audioEvents |= AE_UI_CLICK;
            pushHaptic(1, 0.2f, 0.05f);
        } else if (bPressed || handRestart) {
            handNavHold_ = 0.0f;
            startRun(input);
        } else if (menuPressed || handMenu) {
            handNavHold_ = 0.0f;
            race.phase = RacePhase::Menu;
            setStage(race.stageIndex);
        }
        updateBikeTransform(0, headRoll);
        return;
    }

    if (race.phase == RacePhase::Finished) {
        bike.speed = std::max(0.0f, bike.speed - 5.0f * dt);
        bike.brake = 0;
        bike.pedaling = false;
        if (bike.speed > 0.2f) {
            bike.s = std::min(track.total - 1, bike.s + bike.speed * dt);
            bike.worldY = track.surfaceHeight(bike.s, bike.lat);
            float wheelCirc = 2.0f * 3.14159265f * 0.38f;
            bike.wheelSpin += (bike.speed / wheelCirc) * dt * 2.0f * 3.14159265f;
        }
        if (std::fabs(handSteer) > 0.72f) handNavHold_ += dt; else handNavHold_ = 0.0f;
        bool handMenu = (handNavHold_ >= 0.55f);
        if (aPressed) {
            handNavHold_ = 0.0f;
            startRun(input);
        } else if (bPressed || menuPressed || handMenu) {
            handNavHold_ = 0.0f;
            race.phase = RacePhase::Menu;
            setStage(race.stageIndex);
        }
        updateBikeTransform(0, headRoll);
        return;
    }
    handNavHold_ = 0.0f;

    if (race.phase == RacePhase::Countdown) {
        race.countdown -= dt;
        race.gateDrop = clampf(1.0f - race.countdown / 3.6f, 0.0f, 1.0f);
        int n = (int)std::ceil(race.countdown);
        if (n != prevCountdownInt_ && n >= 0 && n <= 3) {
            float amp = (n == 0) ? 0.65f : 0.25f;
            pushHaptic(0, amp, n == 0 ? 0.14f : 0.06f);
            pushHaptic(1, amp, n == 0 ? 0.14f : 0.06f);
            prevCountdownInt_ = n;
        }
        bike.speed = 0;
        bike.forkComp = approach(bike.forkComp, 0, 8, dt);
        updateBikeTransform(0, headRoll);
        if (race.countdown <= 0) {
            race.phase = RacePhase::Racing;
            race.elapsed = 0;
            bike.speed = 3.2f;
            LOGI("GO");
        }
        return;
    }

    if (race.phase == RacePhase::Crashed) {
        race.crashTimer += dt;
        race.respawnTimer += dt;
        bike.crashT += dt;
        bike.speed = 0;
        bike.brake = 0;
        bike.pedaling = false;
        bike.worldY = std::max(bike.worldY - 2.0f * dt, track.surfaceHeight(bike.s, bike.lat) + 0.2f);
        if (race.crashTimer > 1.6f || aPressed || bPressed) respawn(false);
        updateBikeTransform(0, headRoll);
        return;
    }

    if (!appFocused) {
        updateBikeTransform(0, headRoll);
        return;
    }

    if (menuPressed) {
        race.phase = RacePhase::Paused;
        race.audioEvents |= AE_UI_CLICK;
        updateBikeTransform(0, headRoll);
        return;
    }

    race.elapsed += dt;
    if (race.splitPopup > 0) race.splitPopup = std::max(0.0f, race.splitPopup - dt);
    if (race.finishFlash > 0) race.finishFlash = std::max(0.0f, race.finishFlash - dt * 0.5f);
    if (race.calloutTimer > 0) race.calloutTimer = std::max(0.0f, race.calloutTimer - dt);
    if (race.comboTimer > 0) {
        race.comboTimer = std::max(0.0f, race.comboTimer - dt);
        if (race.comboTimer <= 0.0f) race.flowCombo = 1;
    }
    if (nearMissCooldown_ > 0) nearMissCooldown_ = std::max(0.0f, nearMissCooldown_ - dt);
    if (glanceCooldown_ > 0) glanceCooldown_ = std::max(0.0f, glanceCooldown_ - dt);
    if (rockBounceCooldown_ > 0) rockBounceCooldown_ = std::max(0.0f, rockBounceCooldown_ - dt);
    bike.impactFlash = std::max(0.0f, bike.impactFlash - dt * 2.4f);

    float prevS = bike.s;
    float prevLat = bike.lat;
    auto smpNow = track.sample(bike.s);
    bike.surfaceFlags = smpNow.flags;
    float hw = smpNow.width * 0.5f;

    // Steering + optional head-roll body lean assist
    float steerInput = clampf(input.stick[0].x + input.stick[1].x * 0.5f + handSteer + eyeSteer - headRoll * 0.38f, -1.0f, 1.0f);
    if (std::fabs(steerInput) < 0.04f) steerInput = 0;
    bike.steer = approach(bike.steer, steerInput, 18.0f, dt);
    float speedF = clampf(bike.speed / 19.0f, 0.0f, 1.0f);
    float lateralSpeed = bike.steer * (1.45f + 5.15f * speedF);
    if (!bike.grounded) lateralSpeed *= 0.38f;
    bike.lat += lateralSpeed * dt;

    float leanTarget = -bike.steer * (0.18f + 0.22f * speedF) + headRoll * 0.22f;
    bike.lean = approach(bike.lean, leanTarget, 12.0f, dt);

    // Adrenaline charge from carving berms & high-speed flow
    if (bike.grounded && bike.speed > 10.0f) {
        if (std::fabs(smpNow.bank) > 0.10f && std::fabs(bike.steer) > 0.15f) {
            bike.adrenaline = clampf(bike.adrenaline + dt * 0.12f, 0.0f, 1.0f);
        } else if (bike.speed > 16.0f) {
            bike.adrenaline = clampf(bike.adrenaline + dt * 0.025f, 0.0f, 1.0f);
        }
    }

    // Activate Sprint Boost with Grip/Squeeze when adrenaline >= 0.25
    if (sqEdge && bike.adrenaline >= 0.25f && bike.boostTimer <= 0.0f) {
        bike.boostTimer = 1.6f + bike.adrenaline * 1.4f;
        handBoostCooldown_ = 3.0f;
        bike.adrenaline = std::max(0.0f, bike.adrenaline - 0.50f);
        race.audioEvents |= AE_BOOST;
        pushCallout("SPRINT BOOST!", {0.22f, 0.88f, 1.0f, 1.0f}, 1.5f);
        pushHaptic(0, 0.55f, 0.18f);
        pushHaptic(1, 0.55f, 0.18f);
    }
    if (bike.boostTimer > 0.0f) {
        bike.boostTimer = std::max(0.0f, bike.boostTimer - dt);
    }

    float brake = clampf(trigR, 0, 1);
    float pedal = clampf(trigL, 0, 1);
    bike.brake = brake;
    bike.pedaling = bike.grounded && pedal > 0.15f && brake < 0.1f;

    float rollResist = 0.22f + 0.0055f * bike.speed;
    float drag = 0.0023f * bike.speed * bike.speed;
    float slope = -smpNow.tan.y;
    // Authentic steep downhill gravity pull + berm carving pump speed
    float gAccel = kGravity * 1.28f * slope;
    float accel = gAccel - drag - rollResist;

    // Soft off-track shoulder drag before hard crash
    float offDist = std::fabs(bike.lat) - hw;
    if (offDist > 0.25f) {
        bike.offTrackWarn = clampf((offDist - 0.25f) / 1.8f, 0.0f, 1.0f);
        if (bike.grounded) accel -= bike.offTrackWarn * 6.0f;
    } else {
        bike.offTrackWarn = approach(bike.offTrackWarn, 0.0f, 8.0f, dt);
    }

    const float pedalMul = (race.bikeIndex == 3) ? 1.40f : (race.bikeIndex == 5) ? 1.32f : (race.bikeIndex == 2) ? 1.18f : (race.bikeIndex == 4) ? 1.08f : (race.bikeIndex == 1) ? 0.95f : 1.0f;
    const float flowMul  = (race.bikeIndex == 3) ? 1.40f : (race.bikeIndex == 5) ? 1.35f : (race.bikeIndex == 2) ? 1.15f : 1.0f;
    const float topBase  = (race.bikeIndex == 5) ? 35.8f : (race.bikeIndex == 1) ? 34.5f : (race.bikeIndex == 3) ? 32.5f : (race.bikeIndex == 4) ? 32.0f : (race.bikeIndex == 2) ? 30.5f : 31.0f;
    if (bike.grounded) {
        accel += pedal * (bike.speed < 9.0f ? 4.2f : 1.65f) * pedalMul;
        // Berm-carving exit drive & Flow build when carving banked turns cleanly
        if (std::fabs(smpNow.bank) > 0.11f && std::fabs(bike.steer) > 0.12f && brake < 0.1f) {
            accel += 3.2f;
            bike.adrenaline = clampf(bike.adrenaline + 0.06f * flowMul * dt, 0.0f, 1.0f);
        }
        if (bike.boostTimer > 0.0f) accel += 7.8f * pedalMul;
        accel -= brake * 12.5f;
        if (brake > 0.1f && bike.speed > 1.0f) accel -= 1.3f;
    } else {
        if (bike.boostTimer > 0.0f) accel += 1.8f;
        accel -= 0.07f;
    }

    float maxSpeed = bike.boostTimer > 0.0f ? (topBase + 4.5f) : topBase;
    bike.speed += accel * dt;
    bike.speed = clampf(bike.speed, 0.0f, maxSpeed);
    race.maxSpeedKmh = std::max(race.maxSpeedKmh, bike.speed * 3.6f);

    // Biome detection & zone progression callouts
    int newBiome = (bike.s < 460.0f) ? 0 : (bike.s < 1000.0f) ? 1 : (bike.s < 1480.0f) ? 2 : 3;
    if (newBiome != bike.biome && race.phase == RacePhase::Racing) {
        bike.biome = newBiome;
        if (newBiome == 1) pushCallout("BLACKROCK PINE FOREST", {0.42f, 0.92f, 0.56f, 1.0f}, 2.2f);
        else if (newBiome == 2) pushCallout("RED-ROCK CANYON", {1.0f, 0.56f, 0.24f, 1.0f}, 2.2f);
        else if (newBiome == 3) pushCallout("MISTY CREEK VALLEY", {0.38f, 0.88f, 1.0f, 1.0f}, 2.2f);
    }
    bike.inWater = (bike.grounded && bike.s >= 1558.0f && bike.s <= 1632.0f);
    if (bike.inWater && bike.speed > 4.0f) {
        // Realistic alpine creek hydro-drag resistance
        bike.speed = std::max(3.5f, bike.speed - (1.8f + 0.14f * bike.speed) * dt);
    }
    // Realistic rear-tire brake skid / drift intensity
    float targetSkid = 0.0f;
    if (bike.grounded && bike.speed > 5.0f) {
        if (brake > 0.45f) targetSkid = clampf((brake - 0.45f) / 0.45f, 0.0f, 1.0f);
        if (std::fabs(bike.steer) > 0.55f && bike.speed > 11.0f) {
            targetSkid = std::max(targetSkid, clampf((std::fabs(bike.steer) - 0.55f) * 1.6f, 0.0f, 0.85f));
        }
        if (bike.biome == 0) targetSkid *= 1.15f;  // looser alpine snow-gravel grip
    }
    bike.skid = approach(bike.skid, clampf(targetSkid, 0.0f, 1.0f), 14.0f, dt);

    // Advance along course
    bike.s += bike.speed * dt;
    float endS = stageEndS();
    if (bike.s >= endS) {
        bike.s = endS;
        finishRun();
        updateBikeTransform(0, headRoll);
        return;
    }

    // Bunny hop
    if (bike.grounded && aPressed && bike.speed > 1.5f) {
        bike.grounded = false;
        bike.vy = (race.bikeIndex == 2) ? 4.3f : (race.bikeIndex == 5) ? 4.1f : (race.bikeIndex == 1) ? 3.3f : 3.5f;
        bike.airTime = 0;
        bike.worldY = track.surfaceHeight(bike.s, bike.lat) + 0.05f;
        race.audioEvents |= AE_LAUNCH;
        pushHaptic(0, 0.30f, 0.07f);
        pushHaptic(1, 0.30f, 0.07f);
    }

    // Jump lips
    if (bike.grounded) {
        for (auto& j : track.jumps) {
            if (prevS < j.sLip && bike.s >= j.sLip && bike.speed > 4.0f) {
                bike.grounded = false;
                bike.vy = std::max(4.0f, bike.speed * std::sin(j.angle) * 0.95f + 1.15f);
                bike.airTime = 0;
                bike.worldY = track.surfaceHeight(bike.s, bike.lat) + 0.06f;
                bike.forkComp = 0.38f;
                race.audioEvents |= AE_LAUNCH;
                pushHaptic(0, 0.45f, 0.10f);
                pushHaptic(1, 0.45f, 0.10f);
                LOGI("LAUNCH jump lip %.1f speed %.1f vy %.1f", j.sLip, bike.speed, bike.vy);
                break;
            }
        }
    }

    if (bike.grounded) {
        bike.worldY = track.surfaceHeight(bike.s, bike.lat);
        bike.vy = 0;
        bike.airTime = 0;
        // Front fork dives visibly under braking & compresses on rough terrain
        float brakeDive = brake * 0.42f * speedF;
        float bumpWave = (std::sin(bike.s * 5.7f) * 0.55f + std::sin(bike.s * 13.3f) * 0.30f +
                          std::cos(bike.s * 23.1f) * 0.15f);
        float roughScale = (smpNow.flags & TRK_ROCK) ? 1.0f :
                           (smpNow.flags & TRK_BRIDGE) ? 0.65f :
                           (bike.offTrackWarn > 0.15f ? 0.85f : 0.28f);
        float targetFork = clampf(brakeDive + std::max(0.0f, bumpWave) * 0.28f * roughScale * speedF, 0.0f, 1.0f);
        bike.forkComp = approach(bike.forkComp, targetFork, 13.0f, dt);
        // Subtle VR-safe rider body bob + vivid independent handlebar/chassis chatter
        bike.bodyBob = std::sin(bike.s * 3.1f) * (0.008f + 0.014f * roughScale) * speedF;
        bike.bikeJoltY = approach(bike.bikeJoltY, bumpWave * 0.036f * roughScale * speedF - brakeDive * 0.055f, 22.0f, dt);
        bike.bikeJoltRoll = approach(bike.bikeJoltRoll,
                                     std::sin(bike.s * 9.4f) * 0.055f * roughScale * speedF, 18.0f, dt);
        float skidKick = bike.skid * (bike.steer >= 0.0f ? 1.0f : -1.0f) * 0.065f * speedF;
        bike.bikeJoltRoll = approach(bike.bikeJoltRoll, bike.bikeJoltRoll + skidKick, 12.0f, dt);
        float targetPitch = -brake * 0.125f * speedF + (bike.boostTimer > 0.0f ? 0.060f : 0.0f);
        bike.bikePitch = approach(bike.bikePitch, targetPitch, 12.0f, dt);
        float bermSquat = std::fabs(smpNow.bank) * 0.08f * speedF;
        bike.gSquat = approach(bike.gSquat, bermSquat, 7.0f, dt);
    } else {
        bike.airTime += dt;
        bike.worldY += bike.vy * dt;
        bike.vy -= kGravity * dt;
        bike.forkComp = approach(bike.forkComp, 0.0f, 6.0f, dt);
        bike.bikeJoltY = approach(bike.bikeJoltY, 0.045f, 6.0f, dt);
        bike.bikeJoltRoll = approach(bike.bikeJoltRoll, 0.0f, 6.0f, dt);
        bike.bikePitch = approach(bike.bikePitch, clampf(bike.vy * 0.025f, -0.18f, 0.14f), 6.0f, dt);
        bike.gSquat = approach(bike.gSquat, -0.04f, 6.0f, dt);
        float ground = track.surfaceHeight(bike.s, bike.lat);
        if (bike.worldY <= ground) {
            float impact = -bike.vy;
            bike.worldY = ground;
            bike.grounded = true;
            bike.vy = 0;
            bike.lastAirTime = bike.airTime;
            bike.forkComp = clampf(impact / 8.5f, 0.15f, 1.0f);
            bike.bodyBob = -0.035f;
            float landAmp = clampf(impact / 11.0f, 0.25f, 0.90f);
            pushHaptic(0, landAmp, 0.14f);
            pushHaptic(1, landAmp, 0.14f);
            LOGI("LAND impact %.1f air %.2fs speed %.1f", impact, bike.airTime, bike.speed);

            float impactLim = (race.bikeIndex == 4) ? 19.2f : 16.5f;
            if (impact > impactLim || std::fabs(bike.lean) > 0.80f) {
                race.phase = RacePhase::Crashed;
                race.crashCount++;
                race.flowCombo = 1;
                race.comboTimer = 0.0f;
                bike.crashed = true;
                bike.crashT = 0;
                race.crashTimer = 0;
                race.respawnTimer = 0;
                pushHaptic(0, 1.0f, 0.35f);
                pushHaptic(1, 1.0f, 0.35f);
                LOGI("CRASH hard landing");
            } else if (bike.airTime >= 0.35f && std::fabs(bike.lean) < 0.36f) {
                // Clean landing reward!
                race.cleanLandings++;
                race.flowCombo = std::min(5, race.flowCombo + 1);
                race.comboTimer = 4.5f;
                race.flowScore += 400 * race.flowCombo;
                bike.speed = std::min(maxSpeed, bike.speed * 1.07f + 1.6f);
                bike.adrenaline = clampf(bike.adrenaline + 0.28f, 0.0f, 1.0f);
                race.audioEvents |= AE_CLEAN_LAND;
                char buf[48];
                snprintf(buf, sizeof(buf), "CLEAN LANDING  %.1fS  +FLOW", bike.airTime);
                pushCallout(buf, {0.35f, 1.0f, 0.45f, 1.0f}, 2.0f);
            } else {
                bike.speed *= 0.95f;
            }
            bike.airTime = 0;
        }
    }

    // Off-track & obstacle collision with glancing forgiveness + near-miss rewards
    auto smp = track.sample(bike.s);
    float shoulderOut = std::fabs(bike.lat) - smp.width * 0.5f;
    if (shoulderOut > 1.35f && bike.grounded) {
        float sgn = bike.lat > 0 ? -1.0f : 1.0f;
        bike.lat += sgn * (shoulderOut - 1.35f) * 3.5f * dt;
    }
    float maxLat = smp.width * 0.5f + 2.45f;
    if (std::fabs(bike.lat) > maxLat) {
        race.phase = RacePhase::Crashed;
        race.crashCount++;
        race.flowCombo = 1;
        race.comboTimer = 0.0f;
        bike.crashed = true;
        bike.crashT = 0;
        race.crashTimer = 0;
        pushHaptic(0, 1.0f, 0.35f);
        pushHaptic(1, 1.0f, 0.35f);
        LOGI("CRASH off track lat %.1f", bike.lat);
    } else if (bike.speed > 1.2f) {
        Vec3 prevPos = track.worldPoint(prevS, prevLat, 0);
        Vec3 bikePos = track.worldPoint(bike.s, bike.lat, 0);
        float segX = bikePos.x - prevPos.x;
        float segZ = bikePos.z - prevPos.z;
        float segLen2 = segX * segX + segZ * segZ;
        float sMin = std::min(prevS, bike.s) - 2.6f;
        float sMax = std::max(prevS, bike.s) + 2.6f;
        auto obsIt = std::lower_bound(
            track.obstacles.begin(), track.obstacles.end(), sMin,
            [](const Obstacle& o, float val) { return o.s < val; });
        for (; obsIt != track.obstacles.end() && obsIt->s <= sMax; ++obsIt) {
            const auto& o = *obsIt;
            // Skip obstacles far below when airborne (jumping over boulders)
            if (!bike.grounded && (bike.worldY - o.pos.y) > 1.25f) continue;
            {
                float t = (segLen2 > 1e-6f)
                              ? clampf(((o.pos.x - prevPos.x) * segX + (o.pos.z - prevPos.z) * segZ) / segLen2, 0.0f, 1.0f)
                              : 1.0f;
                float cx = prevPos.x + segX * t;
                float cz = prevPos.z + segZ * t;
                float dx = o.pos.x - cx;
                float dz = o.pos.z - cz;
                float dist2 = dx * dx + dz * dz;
                bool isSmallTrailRock = (o.type == 2 && o.radius <= 0.56f);
                float hardR = (o.type == 2) ? (o.radius + 0.24f) : (o.radius + 0.28f);
                if (race.bikeIndex == 4) hardR *= 0.88f;
                float glanceR = o.radius + 0.58f;
                float nearR = o.radius + 1.15f;
                if (isSmallTrailRock) {
                    // Check at front wheel contact (s + 0.45m) for zero-delay, speed-scaled rock bounce!
                    Vec3 fwPos = track.worldPoint(bike.s + 0.45f, bike.lat, 0);
                    float fdx = o.pos.x - fwPos.x;
                    float fdz = o.pos.z - fwPos.z;
                    float fdist2 = std::min(dist2, fdx * fdx + fdz * fdz);
                    float hitR = o.radius + 0.30f;
                    if (fdist2 < hitR * hitR && rockBounceCooldown_ <= 0.0f) {
                        rockBounceCooldown_ = 0.22f;
                        bike.speed *= 0.92f;
                        bike.forkComp = 0.92f;
                        if (bike.grounded && bike.speed > 3.5f) {
                            float kickVy = clampf(0.85f + bike.speed * 0.125f, 1.3f, 4.6f);
                            if (race.bikeIndex == 4) kickVy *= 0.78f;
                            bike.grounded = false;
                            bike.vy = std::max(bike.vy, kickVy);
                            bike.airTime = 0.0f;
                            bike.worldY = std::max(bike.worldY, track.surfaceHeight(bike.s, bike.lat) + 0.06f);
                            bike.bikePitch = 0.12f;
                            race.audioEvents |= AE_LAUNCH;
                        } else {
                            bike.bikeJoltY = 0.09f;
                            race.audioEvents |= AE_GLANCE;
                        }
                        float hAmp = clampf(0.35f + bike.speed / 35.0f, 0.35f, 0.85f);
                        pushHaptic(0, hAmp, 0.12f);
                        pushHaptic(1, hAmp, 0.12f);
                    }
                    continue;
                }
                if (dist2 < hardR * hardR) {
                    race.phase = RacePhase::Crashed;
                    race.crashCount++;
                    race.flowCombo = 1;
                    race.comboTimer = 0.0f;
                    bike.crashed = true;
                    bike.crashT = 0;
                    race.crashTimer = 0;
                    pushHaptic(0, 1.0f, 0.35f);
                    pushHaptic(1, 1.0f, 0.35f);
                    LOGI("CRASH obstacle type %u", o.type);
                    break;
                } else if (dist2 < glanceR * glanceR && glanceCooldown_ <= 0.0f) {
                    // Glancing brush: scrub speed, kick bike away, heavy jolt instead of instant death
                    glanceCooldown_ = 0.75f;
                    bike.speed *= 0.68f;
                    bike.impactFlash = 0.9f;
                    float awayDot = (-dx * smp.right.x - dz * smp.right.z);
                    float pushDir = (awayDot >= 0.0f) ? 1.0f : -1.0f;
                    bike.lat += pushDir * 0.45f;
                    race.audioEvents |= AE_GLANCE;
                    pushCallout("GLANCING HIT!", {1.0f, 0.45f, 0.18f, 1.0f}, 1.2f);
                    pushHaptic(0, 0.75f, 0.16f);
                    pushHaptic(1, 0.75f, 0.16f);
                    break;
                } else if (dist2 < nearR * nearR && bike.speed > 12.0f && nearMissCooldown_ <= 0.0f) {
                    nearMissCooldown_ = 2.2f;
                    race.nearMissCount++;
                    race.flowScore += 250;
                    bike.adrenaline = clampf(bike.adrenaline + 0.16f, 0.0f, 1.0f);
                    race.audioEvents |= AE_NEAR_MISS;
                    pushCallout("NEAR MISS  +FLOW", {1.0f, 0.85f, 0.25f, 1.0f}, 1.4f);
                    pushHaptic(0, 0.20f, 0.06f);
                    pushHaptic(1, 0.20f, 0.06f);
                }
            }
        }
    }

    // Continuous surface & brake haptic feedback (throttled to ~20Hz)
    hapticTick_ += dt;
    if (hapticTick_ >= 0.05f && race.phase == RacePhase::Racing) {
        hapticTick_ = 0.0f;
        if (bike.grounded && bike.speed > 3.0f) {
            float baseRumble = 0.03f + 0.06f * speedF;
            if (smp.flags & TRK_ROCK) baseRumble += 0.18f * speedF;
            else if (smp.flags & TRK_BRIDGE) baseRumble += 0.10f * speedF;
            else if (bike.offTrackWarn > 0.1f) baseRumble += 0.16f * bike.offTrackWarn;
            pushHaptic(0, baseRumble, 0.055f);
            pushHaptic(1, baseRumble, 0.055f);
        }
        if (bike.brake > 0.20f && bike.grounded && bike.speed > 2.5f) {
            pushHaptic(1, 0.12f + 0.25f * bike.brake * speedF, 0.055f);
        }
    }

    // Checkpoints & live split delta
    while (race.nextCp < (int)track.checkpoints.size() &&
           bike.s >= track.checkpoints[race.nextCp]) {
        int cpIdx = race.nextCp;
        race.lastCp = cpIdx;
        race.split[cpIdx] = race.elapsed;
        if (cpIdx < 4 && race.bestSplit[cpIdx] > 0.0f) {
            race.splitDelta = race.elapsed - race.bestSplit[cpIdx];
            race.hasSplitDelta = true;
        } else {
            race.hasSplitDelta = false;
        }
        race.splitPopup = 3.2f;
        race.checkpointFlash = 1;
        race.nextCp++;
        bike.adrenaline = clampf(bike.adrenaline + 0.15f, 0.0f, 1.0f);
        pushHaptic(0, 0.35f, 0.10f);
        pushHaptic(1, 0.35f, 0.10f);
        LOGI("CHECKPOINT %d at %.2f (delta %.2f)", race.nextCp, race.elapsed, race.splitDelta);
    }

    scanUpcomingFeature();

    if (bPressed) respawn(true);

    // Physical 29er wheel angular velocity (0.38m radius): locks/slips on hard brake, free-spins in mid-air!
    constexpr float kWheelRadius = 0.38f;
    if (bike.grounded) {
        float slip = 1.0f - clampf((bike.brake - 0.52f) * 1.95f, 0.0f, 0.88f);
        float targetOmega = (bike.speed / kWheelRadius) * slip;
        bike.wheelAngVel = approach(bike.wheelAngVel, targetOmega, 26.0f, dt);
    } else {
        // Free-spin with light hub bearing drag; pulling front brake in mid-air visibly stops the wheel
        bike.wheelAngVel *= std::exp(-0.55f * dt);
        bike.wheelAngVel = std::max(0.0f, bike.wheelAngVel - bike.brake * 32.0f * dt);
    }
    bike.wheelSpin += bike.wheelAngVel * dt;
    updateBikeTransform(0, headRoll);
}

void Game::updateBikeTransform(float headPitch, float headRoll) {
    (void)headPitch;
    (void)headRoll;
    auto smp = track.sample(bike.s);
    float yaw = std::atan2(-smp.tan.x, -smp.tan.z) - bike.steer * 0.22f;
    float pitch = std::asin(clampf(smp.tan.y, -1.0f, 1.0f));
    float roll = smp.bank * 0.92f + bike.lean;
    if (!bike.grounded) {
        pitch += clampf(bike.vy * 0.035f, -0.42f, 0.42f);
        roll += bike.steer * 0.12f;
    }
    if (race.phase == RacePhase::Crashed) {
        float t = bike.crashT;
        roll += std::sin(t * 10.0f) * 0.95f;
        pitch -= std::min(0.9f, t * 1.4f);
    }
    float tuckDrop = (race.phase == RacePhase::Racing && bike.handControlActive)
                         ? clampf(-bike.handPostureVis, 0.0f, 1.0f) * 0.11f
                         : 0.0f;
    float bob = race.phase == RacePhase::Racing ? (bike.bodyBob - bike.gSquat - tuckDrop) : 0.0f;
    Vec3 eye = track.worldPoint(bike.s, bike.lat, 0);
    float groundY = bike.grounded ? track.surfaceHeight(bike.s, bike.lat) : bike.worldY;
    eye.y = groundY + eyeHeight + bob;
    // VR Comfort: keep horizon strictly gravity-level in Menu/Countdown/Paused/Finished,
    // and stabilize camera pitch/roll while Racing so inner-ear never conflicts with steep slopes;
    // the 3D bike chassis still gets 100% of the aggressive downhill pitch, brake nose-dive & carving bank!
    float camPitch = (race.phase == RacePhase::Racing) ? (pitch * 0.22f) : 0.0f;
    float camRoll  = (race.phase == RacePhase::Racing) ? (roll  * 0.18f) : 0.0f;
    Quat qCam = quatFromEuler(yaw, camPitch, camRoll);
    bike.riderRoot = Mat4::translation(eye) * Mat4::fromQuat(qCam);

    float jY = race.phase == RacePhase::Racing ? bike.bikeJoltY : 0.0f;
    float jR = race.phase == RacePhase::Racing ? bike.bikeJoltRoll : 0.0f;
    float jP = race.phase == RacePhase::Racing ? bike.bikePitch : 0.0f;
    Quat qBike = quatFromEuler(yaw, pitch, roll);
    Mat4 bikeBasis = Mat4::translation(eye) * Mat4::fromQuat(qBike);
    Mat4 chassisDelta = Mat4::translation({0, -eyeHeight + 0.03f + jY, +0.34f}) *
                        Mat4::fromQuat(quatFromEuler(0.0f, jP, jR));
    bike.bikeRoot = bikeBasis * chassisDelta;
    bike.eyeWorld = eye;
}
