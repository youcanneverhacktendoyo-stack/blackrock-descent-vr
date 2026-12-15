#pragma once
#include "gmath.h"
#include "assets.h"
#include <vector>
#include <cstdint>

struct TrackSample {
    float s = 0;
    Vec3 pos;
    Vec3 tan{0, 0, -1};
    Vec3 right{1, 0, 0};
    Vec3 up{0, 1, 0};
    float width = 5;
    float bank = 0;
    float ramp = 0;
    uint32_t flags = 0;
    float cp = -1;
};

struct Jump {
    float sStart = 0, sLip = 0, sLand = 0, lipHeight = 0, angle = 0, landSlope = 0;
};

struct Obstacle {
    Vec3 pos;
    float radius = 0.5f;
    uint32_t type = 0;
    float s = 0;
};

enum TrackFlags : uint32_t {
    TRK_START = 1,
    TRK_FINISH = 2,
    TRK_CP = 4,
    TRK_JUMP = 8,
    TRK_LIP = 16,
    TRK_ROCK = 32,
    TRK_WALL = 64,
    TRK_BRIDGE = 128,
    TRK_LOGDROP = 256,
};

class TrackData {
public:
    bool load(const Assets& assets);
    TrackSample sample(float s) const;
    float surfaceHeight(float s, float lat) const;
    Vec3 worldPoint(float s, float lat, float lift = 0) const;
    float yawAt(float s) const;
    int chunkAt(const Vec3& pos) const;
    const Jump* jumpAt(float s) const;

    std::vector<TrackSample> samples;
    std::vector<Jump> jumps;
    std::vector<float> checkpoints;
    std::vector<Obstacle> obstacles;
    float total = 0;
    float startS = 14;
    float finishS = 0;
    float startY = 200;
    float chunkSize = 60.0f;
};
