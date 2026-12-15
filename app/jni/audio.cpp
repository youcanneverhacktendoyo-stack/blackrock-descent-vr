#include "audio.h"
#include <android/log.h>
#include <cmath>
#include <cstring>
#include <algorithm>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockAudio", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockAudio", __VA_ARGS__)

namespace {
constexpr float kSampleRate = 48000.0f;
inline float clampAudio(float v) { return std::max(-0.95f, std::min(0.95f, v)); }

enum InternalAudioBits : uint32_t {
    IA_COUNTDOWN_TICK = 1u << 16,
    IA_COUNTDOWN_GO   = 1u << 17,
    IA_CHECKPOINT     = 1u << 18,
    IA_CRASH          = 1u << 19,
    IA_FINISH         = 1u << 20,
    IA_LANDING        = 1u << 21,
};
}  // namespace

bool Audio::init() {
    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        LOGE("createStreamBuilder failed");
        return false;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSampleRate(builder, (int32_t)kSampleRate);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(builder, &Audio::callback, this);

    aaudio_result_t r = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    if (r != AAUDIO_OK || !stream_) {
        LOGE("openStream failed %d", r);
        return false;
    }
    r = AAudioStream_requestStart(stream_);
    if (r != AAUDIO_OK) {
        LOGE("requestStart failed %d", r);
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    LOGI("AAudio stream started (%d Hz)", AAudioStream_getSampleRate(stream_));
    return true;
}

void Audio::shutdown() {
    if (stream_) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }
}

aaudio_data_callback_result_t Audio::callback(AAudioStream* stream, void* user,
                                              void* audioData, int32_t numFrames) {
    (void)stream;
    auto* self = static_cast<Audio*>(user);
    self->render(static_cast<float*>(audioData), numFrames);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void Audio::update(Game& game, float dt, bool active) {
    (void)dt;
    speed_.store(clampf(game.bike.speed / 28.0f, 0, 1), std::memory_order_relaxed);
    brake_.store(clampf(game.bike.brake, 0, 1), std::memory_order_relaxed);
    steer_.store(clampf(game.bike.steer, -1, 1), std::memory_order_relaxed);
    ground_.store(game.bike.grounded ? 1.0f : 0.0f, std::memory_order_relaxed);
    progress_.store(game.getProgress(), std::memory_order_relaxed);
    fork_.store(clampf(game.bike.forkComp, 0, 1), std::memory_order_relaxed);
    phase_.store((int)game.race.phase, std::memory_order_relaxed);
    active_.store(active && game.race.phase != RacePhase::Paused, std::memory_order_relaxed);
    pedaling_.store(game.bike.pedaling, std::memory_order_relaxed);
    boosting_.store(game.bike.boostTimer > 0.0f, std::memory_order_relaxed);
    inWater_.store(game.bike.inWater, std::memory_order_relaxed);
    surface_.store(game.bike.surfaceFlags, std::memory_order_relaxed);

    uint32_t ev = game.consumeAudioEvents();
    int phase = (int)game.race.phase;
    if (phase == (int)RacePhase::Countdown) {
        int n = (int)std::ceil(game.race.countdown);
        if (n != prevCountdown_ && n >= 0 && n <= 3) {
            ev |= (n > 0) ? IA_COUNTDOWN_TICK : IA_COUNTDOWN_GO;
            prevCountdown_ = n;
        }
    } else {
        prevCountdown_ = 99;
    }
    if (game.race.lastCp != prevCp_ && game.race.lastCp >= 0) {
        ev |= IA_CHECKPOINT;
        prevCp_ = game.race.lastCp;
    }
    if (phase != prevPhase_) {
        if (phase == (int)RacePhase::Crashed) ev |= IA_CRASH;
        if (phase == (int)RacePhase::Finished) ev |= IA_FINISH;
        if (phase == (int)RacePhase::Menu) prevCp_ = -1;
        prevPhase_ = phase;
    }
    float fk = clampf(game.bike.forkComp, 0, 1);
    if (fk > 0.35f && lastFork_ < 0.15f && game.bike.grounded) {
        ev |= IA_LANDING;
    }
    lastFork_ = fk;
    if (ev != 0) {
        pendingEvents_.fetch_or(ev, std::memory_order_relaxed);
    }
}

void Audio::render(float* out, int32_t frames) {
    const float speed = speed_.load(std::memory_order_relaxed);
    const float brake = brake_.load(std::memory_order_relaxed);
    const float ground = ground_.load(std::memory_order_relaxed);
    const float progress = progress_.load(std::memory_order_relaxed);
    const bool active = active_.load(std::memory_order_relaxed);
    const bool pedaling = pedaling_.load(std::memory_order_relaxed);
    const bool boosting = boosting_.load(std::memory_order_relaxed);
    const uint32_t surface = surface_.load(std::memory_order_relaxed);
    const bool inWater = inWater_.load(std::memory_order_relaxed);
    const int phase = phase_.load(std::memory_order_relaxed);

    uint32_t ev = pendingEvents_.exchange(0, std::memory_order_relaxed);
    if (ev) {
        if (ev & IA_CRASH) { impactEnv_ = 1.25f; hissEnv_ = 0.55f; }
        if (ev & IA_LANDING) { impactEnv_ = std::max(impactEnv_, 0.62f); hissEnv_ = 0.42f; }
        if (ev & AE_GLANCE) { impactEnv_ = std::max(impactEnv_, 0.72f); }
        if (ev & AE_BOOST) { whooshEnv_ = 1.0f; beepEnv_ = 0.28f; beepFreq_ = 523.25f; beepFreq2_ = 783.99f; beepPhase_ = 0; }
        if (ev & AE_LAUNCH) { whooshEnv_ = std::max(whooshEnv_, 0.45f); hissEnv_ = std::max(hissEnv_, 0.35f); }
        if (ev & AE_CLEAN_LAND) { beepEnv_ = 0.34f; beepFreq_ = 880.0f; beepFreq2_ = 1318.5f; beepPhase_ = 0; }
        if (ev & AE_NEAR_MISS) { whooshEnv_ = std::max(whooshEnv_, 0.55f); }
        if (ev & AE_UI_CLICK) { beepEnv_ = 0.16f; beepFreq_ = 1100.0f; beepFreq2_ = 0; beepPhase_ = 0; }
        if (ev & IA_COUNTDOWN_TICK) { beepEnv_ = 0.26f; beepFreq_ = 660.0f; beepFreq2_ = 0; beepPhase_ = 0; }
        if (ev & IA_COUNTDOWN_GO) { beepEnv_ = 0.38f; beepFreq_ = 1046.5f; beepFreq2_ = 1568.0f; beepPhase_ = 0; }
        if (ev & IA_CHECKPOINT) { beepEnv_ = 0.34f; beepFreq_ = 1174.6f; beepFreq2_ = 1760.0f; beepPhase_ = 0; }
        if (ev & IA_FINISH) { beepEnv_ = 0.85f; beepFreq_ = 587.3f; beepFreq2_ = 880.0f; beepPhase_ = 0; }
        if (ev & AE_UNLOCK) { beepEnv_ = 1.0f; beepFreq_ = 659.25f; beepFreq2_ = 1318.5f; beepPhase_ = 0; }
    }

    if (!active) {
        memset(out, 0, sizeof(float) * frames * 2);
        return;
    }

    auto noise = [&]() {
        rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
        return (rng_ & 0xFFFFFF) / 8388608.0f - 1.0f;
    };

    float crowdTarget = 0.0f;
    if (progress < 0.06f) crowdTarget = 0.45f * (1.0f - progress / 0.06f);
    if (progress > 0.90f) crowdTarget = 0.35f + 0.65f * std::min(1.0f, (progress - 0.90f) / 0.1f);
    const bool onRock = (surface & TRK_ROCK) != 0;
    const bool onBridge = (surface & TRK_BRIDGE) != 0;

    for (int i = 0; i < frames; ++i) {
        float nL = noise();
        float nR = noise();

        // Wind rush (clear, punchy speed-driven airflow)
        float windCut = 0.018f + 0.105f * speed + (boosting ? 0.05f : 0.0f);
        windL_ += (nL - windL_) * windCut;
        windR_ += (nR - windR_) * windCut;
        float windGain = 0.10f + 0.56f * speed * speed + (ground < 0.5f ? 0.18f * speed : 0.0f);
        float l = windL_ * windGain;
        float r = windR_ * windGain;

        // Surface-aware tire rolling + gravel/bridge/water texture
        float tireGain = ground * (0.06f + 0.34f * speed);
        float tireCut = onRock ? 0.42f : (onBridge ? 0.16f : 0.24f);
        tireL_ += (nL - tireL_) * tireCut;
        tireR_ += (nR - tireR_) * tireCut;
        l += tireL_ * tireGain;
        r += tireR_ * tireGain;

        if (inWater && speed > 0.05f) {
            float hp = nL - tireL_;
            splashF_ += (hp - splashF_) * 0.35f;
            float sp = splashF_ * (0.25f + 0.45f * speed);
            l += sp;
            r += sp * 0.92f;
        }

        float tickRate = onBridge ? (6.0f + speed * 26.0f) :
                         onRock ? (3.5f + speed * 20.0f) : (1.2f + speed * 10.5f);
        phaseAcc_ += tickRate / kSampleRate;
        if (phaseAcc_ >= 1.0f) {
            phaseAcc_ -= 1.0f;
            tickAcc_ = onBridge ? 1.0f : (onRock ? 0.90f : 0.65f);
        }
        tickAcc_ *= onBridge ? 0.992f : 0.995f;
        if (ground > 0.5f && speed > 0.04f) {
            float surfPulse = onBridge
                ? std::sin(totalTime_ * 2.0 * 3.14159 * 145.0) * tickAcc_ * 0.26f
                : tickAcc_ * tireL_ * (onRock ? 0.28f : 0.14f);
            l += surfPulse;
            r += surfPulse * 0.95f;
        }

        // Authentic MTB freehub ratchet buzz when coasting at speed!
        if (!pedaling && speed > 0.08f) {
            hubAcc_ += (24.0f + speed * 90.0f) / kSampleRate;
            if (hubAcc_ >= 1.0f) {
                hubAcc_ -= 1.0f;
                hubClick_ = 1.0f;
            }
            hubClick_ *= 0.93f;
            float ratchet = std::sin(totalTime_ * 2.0 * 3.14159 * 3150.0) * hubClick_ * 0.095f * speed;
            l += ratchet * 0.85f;
            r += ratchet * 1.0f;
        }

        // Hydraulic disc brake grit + rotor hum
        brakeF_ += (nL - brakeF_) * 0.38f;
        float squeal = std::sin(totalTime_ * 2.0 * 3.14159 * 1580.0) * 0.045f * brake * speed;
        l += brakeF_ * 0.36f * brake * ground + squeal;
        r += brakeF_ * 0.34f * brake * ground + squeal;

        // Suspension hydraulic hiss & boost/launch whoosh
        if (hissEnv_ > 0.005f) {
            float hiss = (nL - windL_) * hissEnv_ * 0.34f;
            l += hiss;
            r += hiss;
            hissEnv_ *= 0.9991f;
            if (hissEnv_ < 0.008f) hissEnv_ = 0;
        }
        if (whooshEnv_ > 0.005f) {
            float w = windL_ * whooshEnv_ * 0.62f +
                      std::sin(totalTime_ * 2.0 * 3.14159 * (190.0 + whooshEnv_ * 240.0)) * whooshEnv_ * 0.16f;
            l += w;
            r += w;
            whooshEnv_ *= 0.9996f;
            if (whooshEnv_ < 0.008f) whooshEnv_ = 0;
        }

        // Landing / crash impact thump
        if (impactEnv_ > 0.001f) {
            float thump = std::sin(totalTime_ * 2.0 * 3.14159 * 58.0) * impactEnv_ * 0.65f;
            l += (windL_ * 2.2f * impactEnv_ + thump);
            r += (windR_ * 2.2f * impactEnv_ + thump);
            impactEnv_ *= 0.9994f;
            if (impactEnv_ < 0.015f) impactEnv_ = 0;
        }

        // Chordal UI & milestone stingers
        if (beepEnv_ > 0.001f) {
            beepPhase_ += 2.0f * 3.14159f * beepFreq_ / kSampleRate;
            float b = std::sin(beepPhase_) * beepEnv_ * 0.38f;
            if (beepFreq2_ > 1.0f) {
                b += std::sin(beepPhase_ * (beepFreq2_ / beepFreq_)) * beepEnv_ * 0.25f;
            }
            l += b;
            r += b;
            beepEnv_ *= 0.9993f;
            if (beepEnv_ < 0.008f) beepEnv_ = 0;
        }

        // Start/finish spectator crowd ambience
        crowdF_ += (nL - crowdF_) * 0.06f;
        l += crowdF_ * crowdTarget * 0.45f;
        r += crowdF_ * crowdTarget * 0.42f;

        // Energetic downhill synth bass pulse during Racing (128 BPM)
        if (phase == (int)RacePhase::Racing) {
            beatAcc_ += (128.0f / 60.0f) / kSampleRate;
            if (beatAcc_ >= 1.0f) beatAcc_ -= 1.0f;
            float beatEnv = std::exp(-beatAcc_ * 6.5f);
            float pulse = std::sin(totalTime_ * 2.0 * 3.14159 * 65.41) * beatEnv * (0.045f + 0.055f * speed);
            l += pulse;
            r += pulse;
        }

        totalTime_ += 1.0 / kSampleRate;
        out[i * 2 + 0] = clampAudio(std::tanh(l));
        out[i * 2 + 1] = clampAudio(std::tanh(r));
    }
}
