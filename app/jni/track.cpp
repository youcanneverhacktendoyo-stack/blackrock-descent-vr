#include "track.h"
#include <android/log.h>
#include <cstring>
#include <cmath>
#include <algorithm>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockTrack", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockTrack", __VA_ARGS__)

namespace {
template <typename T>
T readAt(const std::vector<uint8_t>& d, size_t off) {
    T v{};
    if (off + sizeof(T) <= d.size()) memcpy(&v, d.data() + off, sizeof(T));
    return v;
}
}  // namespace

bool TrackData::load(const Assets& assets) {
    auto data = assets.read("data/track.bin");
    if (data.size() < 32 || memcmp(data.data(), "TRK1", 4) != 0) {
        LOGE("Bad track.bin (%zu bytes)", data.size());
        return false;
    }
    uint32_t version = readAt<uint32_t>(data, 4);
    uint32_t count = readAt<uint32_t>(data, 8);
    uint32_t jumpCount = readAt<uint32_t>(data, 12);
    uint32_t cpCount = readAt<uint32_t>(data, 16);
    total = readAt<float>(data, 20);
    startY = readAt<float>(data, 24);
    LOGI("track v%u samples=%u jumps=%u cps=%u total=%.1f startY=%.1f",
         version, count, jumpCount, cpCount, total, startY);
    size_t off = 32;
    samples.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        auto& s = samples[i];
        s.s = readAt<float>(data, off + 0);
        s.pos = {readAt<float>(data, off + 4), readAt<float>(data, off + 8), readAt<float>(data, off + 12)};
        s.tan = {readAt<float>(data, off + 16), readAt<float>(data, off + 20), readAt<float>(data, off + 24)};
        s.right = {readAt<float>(data, off + 28), readAt<float>(data, off + 32), readAt<float>(data, off + 36)};
        s.up = {readAt<float>(data, off + 40), readAt<float>(data, off + 44), readAt<float>(data, off + 48)};
        s.width = readAt<float>(data, off + 52);
        s.bank = readAt<float>(data, off + 56);
        s.ramp = readAt<float>(data, off + 60);
        s.flags = readAt<uint32_t>(data, off + 64);
        s.cp = readAt<float>(data, off + 68);
        off += 72;
    }
    jumps.resize(jumpCount);
    for (uint32_t i = 0; i < jumpCount; ++i) {
        auto& j = jumps[i];
        j.sStart = readAt<float>(data, off + 0);
        j.sLip = readAt<float>(data, off + 4);
        j.sLand = readAt<float>(data, off + 8);
        j.lipHeight = readAt<float>(data, off + 12);
        j.angle = readAt<float>(data, off + 16);
        j.landSlope = readAt<float>(data, off + 20);
        off += 32;
    }
    checkpoints.resize(cpCount);
    for (uint32_t i = 0; i < cpCount; ++i) {
        checkpoints[i] = readAt<float>(data, off);
        off += 8;
    }
    startS = 14.0f;
    finishS = 0.0f;
    for (auto& s : samples) {
        if (s.flags & TRK_FINISH) { finishS = s.s; break; }
    }
    if (finishS <= 0) finishS = total - 10;
    LOGI("startS=%.1f finishS=%.1f cp0=%.1f", startS, finishS, checkpoints.empty() ? -1 : checkpoints[0]);

    auto obs = assets.read("data/obstacles.bin");
    if (obs.size() >= 12 && memcmp(obs.data(), "OBS1", 4) == 0) {
        uint32_t oc = readAt<uint32_t>(obs, 4);
        size_t oo = 12;
        obstacles.resize(oc);
        for (uint32_t i = 0; i < oc; ++i) {
            auto& o = obstacles[i];
            float bx = readAt<float>(obs, oo);
            float by = readAt<float>(obs, oo + 4);
            float bz = readAt<float>(obs, oo + 8);
            o.pos = {bx, bz, -by};
            o.radius = readAt<float>(obs, oo + 12);
            o.type = readAt<uint32_t>(obs, oo + 16);
            oo += 20;
        }
        LOGI("obstacles=%u", oc);
    }
    return !samples.empty();
}

TrackSample TrackData::sample(float s) const {
    if (samples.empty()) return {};
    s = clampf(s, 0.0f, total - 0.01f);
    float f = s / 0.5f;
    int i = (int)f;
    i = std::max(0, std::min((int)samples.size() - 2, i));
    float t = f - i;
    const auto& a = samples[i];
    const auto& b = samples[i + 1];
    TrackSample r;
    r.s = s;
    r.pos = lerp(a.pos, b.pos, t);
    r.tan = normalize(lerp(a.tan, b.tan, t));
    r.right = normalize(lerp(a.right, b.right, t));
    r.up = normalize(lerp(a.up, b.up, t));
    r.width = lerpf(a.width, b.width, t);
    r.bank = lerpf(a.bank, b.bank, t);
    r.ramp = lerpf(a.ramp, b.ramp, t);
    r.flags = a.flags;
    r.cp = a.cp;
    return r;
}

float TrackData::surfaceHeight(float s, float lat) const {
    auto smp = sample(s);
    return smp.pos.y + lat * std::tan(smp.bank) + smp.ramp;
}

Vec3 TrackData::worldPoint(float s, float lat, float lift) const {
    auto smp = sample(s);
    Vec3 p = smp.pos + smp.right * lat;
    p.y += lat * std::tan(smp.bank) + smp.ramp + lift;
    return p;
}

float TrackData::yawAt(float s) const {
    auto smp = sample(s);
    return std::atan2(-smp.tan.x, -smp.tan.z);
}

int TrackData::chunkAt(const Vec3& pos) const {
    if (samples.empty()) return 0;
    float best = 1e18f;
    int bestI = 0;
    for (int i = 0; i < (int)samples.size(); i += 8) {
        float dx = samples[i].pos.x - pos.x;
        float dz = samples[i].pos.z - pos.z;
        float d = dx * dx + dz * dz;
        if (d < best) { best = d; bestI = i; }
    }
    int lo = std::max(0, bestI - 16);
    int hi = std::min((int)samples.size() - 1, bestI + 16);
    for (int i = lo; i <= hi; ++i) {
        float dx = samples[i].pos.x - pos.x;
        float dz = samples[i].pos.z - pos.z;
        float d = dx * dx + dz * dz;
        if (d < best) { best = d; bestI = i; }
    }
    return (int)(samples[bestI].s / chunkSize);
}

const Jump* TrackData::jumpAt(float s) const {
    for (auto& j : jumps) {
        if (s >= j.sStart - 2 && s <= j.sLand + 12) return &j;
    }
    return nullptr;
}
