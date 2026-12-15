#include "xr_app.h"
#include "assets.h"
#include "game.h"
#include "renderer.h"
#include "audio.h"
#include <android/log.h>
#include <unistd.h>
#include <cmath>
#include <ctime>
#include <sys/system_properties.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockMain", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockMain", __VA_ARGS__)

namespace {
double nowSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

struct HeadPose {
    Vec3 pos;
    Quat rot;
};

HeadPose centerHead(const XrApp& xr) {
    HeadPose h;
    if (xr.viewCount() < 2) {
        h.rot = {0, 0, 0, 1};
        return h;
    }
    const auto& a = xr.view(0).pose;
    const auto& b = xr.view(1).pose;
    h.pos = {(a.position.x + b.position.x) * 0.5f,
             (a.position.y + b.position.y) * 0.5f,
             (a.position.z + b.position.z) * 0.5f};
    Quat qa{a.orientation.x, a.orientation.y, a.orientation.z, a.orientation.w};
    Quat qb{b.orientation.x, b.orientation.y, b.orientation.z, b.orientation.w};
    h.rot = quatNormalize(quatSlerp(quatNormalize(qa), quatNormalize(qb), 0.5f));
    return h;
}

Quat yawOnlyQuat(const Quat& q) {
    Vec3 f = quatRotate(quatNormalize(q), {0, 0, -1});
    f.y = 0.0f;
    float len = std::sqrt(f.x * f.x + f.z * f.z);
    if (len < 1e-4f) return {0, 0, 0, 1};
    float yaw = std::atan2(-f.x / len, -f.z / len);
    return quatFromEuler(yaw, 0.0f, 0.0f);
}

HeadPose relativePose(const HeadPose& start, const XrPosef& pose) {
    Quat q{pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w};
    q = quatNormalize(q);
    Quat inv = quatConj(start.rot);
    HeadPose r;
    r.rot = quatNormalize(quatMul(inv, q));
    Vec3 p{pose.position.x - start.pos.x, pose.position.y - start.pos.y, pose.position.z - start.pos.z};
    r.pos = quatRotate(inv, p);
    r.pos.x = clampf(r.pos.x, -0.35f, 0.35f);
    r.pos.y = clampf(r.pos.y, -0.35f, 0.35f);
    r.pos.z = clampf(r.pos.z, -0.35f, 0.35f);
    return r;
}

void extractPitchRoll(const Quat& q, float& pitch, float& roll) {
    Vec3 fwd = quatRotate(q, {0, 0, -1});
    Vec3 up = quatRotate(q, {0, 1, 0});
    pitch = std::asin(clampf(fwd.y, -1.0f, 1.0f));
    roll = std::atan2(-up.x, std::max(0.15f, up.y));
    roll = clampf(roll, -0.65f, 0.65f);
}
}  // namespace

extern "C" void android_main(android_app* app) {
    XrApp xr;
    if (!xr.init(app)) {
        LOGE("XR init failed");
        while (!app->destroyRequested) {
            int events;
            void* source = nullptr;
            ALooper_pollOnce(50, nullptr, &events, &source);
            if (source) {
                auto* src = (android_poll_source*)source;
                if (src->process) src->process(app, src);
            }
        }
        xr.shutdown();
        return;
    }

    Assets assets;
    assets.mgr = app->activity->assetManager;
    Game game;
    Renderer renderer;
    Audio audio;
    if (!game.init(assets, app->activity->internalDataPath)) {
        LOGE("Game init failed");
    }
    if (!renderer.init(assets, game.track)) {
        LOGE("Renderer init failed");
    }
    if (!audio.init()) {
        LOGE("Audio init failed (continuing without audio)");
    }

    HeadPose startHead;
    bool haveStart = false;
    double lastTime = nowSeconds();
    float appTime = 0;
    int fastSteps = 1;
    bool saveEye = false;
    {
        char v[PROP_VALUE_MAX] = {};
        if (__system_property_get("debug.mtb.fast", v) > 0) {
            int n = atoi(v);
            if (n > 1) fastSteps = std::min(60, n);
        }
        if (__system_property_get("debug.mtb.eye", v) > 0 && v[0] == '1') saveEye = true;
    }
    LOGI("fastSteps=%d saveEye=%d", fastSteps, saveEye ? 1 : 0);

    while (xr.update()) {
        double now = nowSeconds();
        float dt = (float)std::min(0.05, std::max(0.0, now - lastTime));
        lastTime = now;
        if (!xr.beginFrame()) {
            usleep(3000);
            continue;
        }
        appTime += dt;
        HeadPose currentHead = centerHead(xr);
        if (!haveStart) {
            startHead = currentHead;
            startHead.rot = yawOnlyQuat(currentHead.rot);
            haveStart = true;
        }

        // Compute relative head pose before game update so real head roll assists body lean
        HeadPose relHead;
        {
            Quat inv = quatConj(startHead.rot);
            relHead.rot = quatNormalize(quatMul(inv, currentHead.rot));
            Vec3 p = currentHead.pos - startHead.pos;
            relHead.pos = quatRotate(inv, p);
            relHead.pos.x = clampf(relHead.pos.x, -0.35f, 0.35f);
            relHead.pos.y = clampf(relHead.pos.y, -0.35f, 0.35f);
            relHead.pos.z = clampf(relHead.pos.z, -0.35f, 0.35f);
        }
        float headPitch = 0, headRoll = 0;
        extractPitchRoll(relHead.rot, headPitch, headRoll);

        XrInput frameInput = xr.input();
        frameInput.headPos = currentHead.pos;
        frameInput.headRot = currentHead.rot;
        for (int si = 0; si < fastSteps; ++si) {
            game.update(dt, frameInput, headPitch, headRoll, xr.sessionRunning());
        }
        if (game.race.needsRecenter) {
            startHead = currentHead;
            startHead.rot = yawOnlyQuat(currentHead.rot);
            game.consumeRecenter();
            relHead.rot = quatNormalize(quatMul(quatConj(startHead.rot), currentHead.rot));
            relHead.pos = {0, 0, 0};
            LOGI("View recentered for run start");
        }

        // Dispatch OpenXR controller haptic feedback
        HapticCmd haptics[2];
        game.consumeHaptics(haptics);
        for (int hand = 0; hand < 2; ++hand) {
            if (haptics[hand].amp > 0.005f && haptics[hand].dur > 0.001f) {
                xr.vibrate(hand, haptics[hand].amp, haptics[hand].dur);
            }
        }

        Mat4 relHeadMat = matFromTrs(relHead.pos, relHead.rot, {1, 1, 1});
        Mat4 headWorld = game.bike.riderRoot * relHeadMat;

        audio.update(game, dt, xr.sessionRunning());
        renderer.update(game, appTime, headWorld);
        renderer.renderShadowMap(game);

        for (int eye = 0; eye < xr.viewCount(); ++eye) {
            xr.bindEye(eye);
            HeadPose relEye = relativePose(startHead, xr.view(eye).pose);
            Mat4 eyeWorld = game.bike.riderRoot * matFromTrs(relEye.pos, relEye.rot, {1, 1, 1});
            Mat4 viewMat = eyeWorld.inverseRigid();
            const XrFovf& fov = xr.view(eye).fov;
            Mat4 proj = perspectiveFromFov(fov.angleLeft, fov.angleRight, fov.angleUp,
                                           fov.angleDown, 0.05f, 650.0f);
            renderer.renderEye(eye, xr.eyeWidth(), xr.eyeHeight(), xr.view(eye), viewMat, proj,
                               game, headWorld);
            static float lastEyeSave = -100.0f;
            if (saveEye && eye == 0 && appTime - lastEyeSave > 5.0f) {
                renderer.debugSaveEye(app->activity->externalDataPath);
                lastEyeSave = appTime;
            }
            xr.endEye(eye);
        }
        xr.endFrame();
    }

    audio.shutdown();
    renderer.shutdown();
    xr.shutdown();
}
