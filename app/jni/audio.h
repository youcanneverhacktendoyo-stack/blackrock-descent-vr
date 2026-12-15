#pragma once
#include <aaudio/AAudio.h>
#include <atomic>
#include "game.h"

class Audio {
public:
    bool init();
    void shutdown();
    void update(Game& game, float dt, bool active);

private:
    static aaudio_data_callback_result_t callback(AAudioStream* stream, void* user,
                                                  void* audioData, int32_t numFrames);
    void render(float* out, int32_t frames);

    AAudioStream* stream_ = nullptr;
    std::atomic<float> speed_{0};
    std::atomic<float> brake_{0};
    std::atomic<float> steer_{0};
    std::atomic<float> ground_{1};
    std::atomic<float> progress_{0};
    std::atomic<float> fork_{0};
    std::atomic<int> phase_{0};
    std::atomic<bool> active_{false};
    std::atomic<bool> pedaling_{false};
    std::atomic<bool> boosting_{false};
    std::atomic<bool> inWater_{false};
    std::atomic<uint32_t> surface_{0};
    std::atomic<uint32_t> pendingEvents_{0};

    // Audio-thread-only DSP state
    uint32_t rng_ = 0x12345678;
    float windL_ = 0, windR_ = 0;
    float tireL_ = 0, tireR_ = 0;
    float brakeF_ = 0;
    float crowdF_ = 0;
    float impactEnv_ = 0;
    float beepEnv_ = 0;
    float beepPhase_ = 0;
    float beepFreq_ = 880;
    float beepFreq2_ = 0;
    float whooshEnv_ = 0;
    float hissEnv_ = 0;
    float hubAcc_ = 0;
    float hubClick_ = 0;
    float phaseAcc_ = 0;
    float beatAcc_ = 0;
    float splashF_ = 0;
    float tickAcc_ = 0;
    double totalTime_ = 0;

    // Game-thread-only edge tracking
    int prevCountdown_ = 99;
    int prevCp_ = -1;
    int prevPhase_ = 0;
    float lastFork_ = 0;
};
