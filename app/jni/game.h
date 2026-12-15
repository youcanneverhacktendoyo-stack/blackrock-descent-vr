#pragma once
#include "track.h"
#include "xr_app.h"
#include <string>
#include <cstdio>
#include <cstdint>

enum class RacePhase { Menu, Countdown, Racing, Paused, Crashed, Finished };

enum AudioEventBits : uint32_t {
    AE_LAUNCH = 1u << 0,
    AE_CLEAN_LAND = 1u << 1,
    AE_BOOST = 1u << 2,
    AE_GLANCE = 1u << 3,
    AE_NEAR_MISS = 1u << 4,
    AE_UI_CLICK = 1u << 5,
    AE_UNLOCK = 1u << 6,
};

struct HapticCmd {
    float amp = 0.0f;
    float dur = 0.0f;
};

struct BikeState {
    float s = 14;
    float lat = 0;
    float speed = 0;
    float worldY = 0;
    float vy = 0;
    bool grounded = true;
    bool crashed = false;
    bool pedaling = false;
    float steer = 0;
    float lean = 0;
    float pitchExtra = 0;
    float forkComp = 0;
    float wheelSpin = 0;
    float brake = 0;
    float crashT = 0;
    float bodyBob = 0;
    float adrenaline = 0.35f;
    float boostTimer = 0.0f;
    float airTime = 0.0f;
    float lastAirTime = 0.0f;
    float offTrackWarn = 0.0f;
    float impactFlash = 0.0f;
    float bikePitch = 0.0f;
    float bikeJoltY = 0.0f;
    float bikeJoltRoll = 0.0f;
    float gSquat = 0.0f;
    float wheelAngVel = 0.0f;
    float skid = 0.0f;
    int biome = 0;        // 0=Snowline, 1=PineForest, 2=RedRockCanyon, 3=CreekValley
    bool inWater = false;
    bool handControlActive = false;
    bool eyeTrackingActive = false;
    float handSteerVis = 0.0f;
    float handPostureVis = 0.0f;  // -1=lowered(accel), 0=neutral, +1=raised(brake)
    bool handTracked[2] = {false, false};
    Vec3 handLocalPos[2] = {};
    float handPinch[2] = {0.0f, 0.0f};
    uint32_t surfaceFlags = 0;
    Mat4 riderRoot;  // eye-level rider transform
    Mat4 bikeRoot;   // ground-level bike transform
    Vec3 eyeWorld;
};

struct RaceState {
    RacePhase phase = RacePhase::Menu;
    float countdown = 0;
    float elapsed = 0;
    float finishTime = 0;
    float bestTime = 0;
    int nextCp = 0;
    int lastCp = -1;
    int medal = 0;  // 0 none, 1 bronze, 2 silver, 3 gold
    float split[4] = {0, 0, 0, 0};
    float bestSplit[4] = {0, 0, 0, 0};
    float splitDelta = 0;
    bool hasSplitDelta = false;
    bool newBest = false;
    float splitPopup = 0;
    float crashTimer = 0;
    float respawnTimer = 0;
    int checkpointFlash = 0;
    float finishFlash = 0;
    bool needsRecenter = false;
    float gateDrop = 0;

    // Commercial gameplay & VR comfort state
    int comfortLevel = 1;  // 0=LOW, 1=MED, 2=HIGH
    bool headLeanEnabled = true;
    static constexpr int kNumStages = 5;
    static constexpr int kNumBikes = 6;
    int stageIndex = 0;    // 0=AlpineSummit, 1=PineForest, 2=RedRockCanyon, 3=MistyCreek, 4=AuroraNight
    int bikeIndex = 0;     // 0=EnduroPro, 1=DHCarbon, 2=SlopeTrick, 3=TrailEMTB, 4=GlacierTitan, 5=ApexProto
    float stageBestTime[kNumStages] = {0, 0, 0, 0, 0};
    int flowScore = 0;
    int flowCombo = 1;
    float comboTimer = 0.0f;
    int crashCount = 0;
    int runBasePts = 0;
    int runTimePts = 0;
    int runStylePts = 0;
    int runCleanPts = 0;
    int runTotalPts = 0;
    char runRank = 'C';
    int careerPoints = 0;
    int totalRuns = 0;
    uint32_t unlockedStagesMask = 1u;
    uint32_t unlockedBikesMask = 1u;
    std::string justUnlockedText;
    std::string calloutText;
    float calloutTimer = 0;
    Vec4 calloutColor{1.0f, 0.78f, 0.25f, 1.0f};
    int nearMissCount = 0;
    int cleanLandings = 0;
    float maxSpeedKmh = 0;
    uint32_t upcomingFeature = 0;
    float upcomingDist = 0;
    HapticCmd haptic[2];
    uint32_t audioEvents = 0;
    float gazeDwell = 0.0f;
    float eyeYawVis = 0.0f;
    float eyePitchVis = 0.0f;
};

class Game {
public:
    bool init(const Assets& assets, const char* internalDataPath);
    void update(float dt, const XrInput& input, float headPitch, float headRoll, bool appFocused);
    void consumeRecenter() { race.needsRecenter = false; }
    uint32_t consumeAudioEvents() {
        uint32_t e = race.audioEvents;
        race.audioEvents = 0;
        return e;
    }
    void consumeHaptics(HapticCmd out[2]) {
        out[0] = race.haptic[0];
        out[1] = race.haptic[1];
        race.haptic[0] = {};
        race.haptic[1] = {};
    }

    TrackData track;
    BikeState bike;
    RaceState race;
    float eyeHeight = 1.40f;
    float getProgress() const;
    float getSpeedKmh() const { return bike.speed * 3.6f; }
    const char* medalName() const;
    const char* comfortName() const;
    const char* stageName() const;
    const char* bikeName() const;
    bool isStageUnlocked(int idx) const;
    bool isBikeUnlocked(int idx) const;
    int stageUnlockCost(int idx) const;
    int bikeUnlockCost(int idx) const;
    int nextUnlockPoints() const;
    float stageStartS() const;
    float stageEndS() const;
    float currentBestTime() const;
    const char* upcomingFeatureName() const;

private:
    void startRun(const XrInput& input);
    void respawn(bool manual);
    void finishRun();
    void saveBest();
    void loadBest();
    void saveSettings();
    void loadSettings();
    void saveProgress();
    void loadProgress();
    void pushCallout(const std::string& text, const Vec4& color, float duration = 2.0f);
    void pushHaptic(int hand, float amp, float dur);
    void scanUpcomingFeature();
    void updateBikeTransform(float headPitch, float headRoll);
    bool triggerEdge = false;
    float prevTriggers[2] = {0, 0};
    float prevSqueeze[2] = {0, 0};
    float nearMissCooldown_ = 0;
    float glanceCooldown_ = 0;
    float rockBounceCooldown_ = 0;
    float hapticTick_ = 0;
    int prevCountdownInt_ = 99;
    float neutralHandY_ = -0.30f;
    bool handCalibrated_ = false;
    float bothPinchHold_ = 0.0f;
    float menuPinchHold_ = 0.0f;
    float handNavHold_ = 0.0f;
    float handBoostCooldown_ = 0.0f;
    float stageSwitchCooldown_ = 0.0f;
    void setStage(int idx);
    std::string dataPath_;
    bool autopilot_ = false;
};
