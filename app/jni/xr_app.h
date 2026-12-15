#pragma once
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <android_native_app_glue.h>
#include <vector>
#include <cstdint>
#include "gmath.h"

struct XrHandState {
    bool tracked = false;
    Vec3 palmPos{0, 0, 0};
    Vec3 wristPos{0, 0, 0};
    float pinch = 0.0f;
    bool pinchPressed = false;
    float fist = 0.0f;
};

struct XrEyeGazeState {
    bool valid = false;
    Vec3 origin{0, 0, 0};
    Vec3 dir{0, 0, -1};
    float relYaw = 0.0f;    // radians, +right / -left relative to head forward
    float relPitch = 0.0f;  // radians, +up / -down relative to head forward
};

struct XrInput {
    Vec2 stick[2];
    float trigger[2] = {0, 0};
    float squeeze[2] = {0, 0};
    bool a[2] = {false, false};
    bool b[2] = {false, false};
    bool menu[2] = {false, false};
    bool aPressed[2] = {false, false};
    bool bPressed[2] = {false, false};
    bool menuPressed[2] = {false, false};
    bool anyPressed = false;

    // Native OpenXR Hand Tracking & Eye Gaze
    XrHandState hand[2];
    XrEyeGazeState eye;
    Vec3 headPos{0, 0, 0};
    Quat headRot;
};

class XrApp {
public:
    bool init(android_app* app);
    void shutdown();

    bool update();
    bool beginFrame();
    void bindEye(int eye);
    void endEye(int eye);
    void endFrame();

    bool sessionRunning() const { return sessionRunning_; }
    const XrFrameState& frameState() const { return frameState_; }
    const XrView& view(int eye) const { return views_[eye]; }
    int viewCount() const { return viewCount_; }
    int eyeWidth() const { return width_; }
    int eyeHeight() const { return height_; }
    const XrInput& input() const { return input_; }
    XrSpace playSpace() const { return space_; }
    bool handTrackingSupported() const { return handTrackingEnabled_; }
    bool eyeGazeSupported() const { return eyeGazeEnabled_; }

    void vibrate(int hand, float amplitude, float seconds);
    void requestExit() { exitRequested_ = true; }
    android_app* androidApp() const { return app_; }

private:
    bool createInstance();
    bool createEgl();
    bool createSession();
    bool createSwapchain();
    bool createActions();
    void createHandTrackers();
    void attachActions();
    void pollEvents();
    void readInput();
    void readHandsAndEye();
    static void onAppCmd(android_app* app, int32_t cmd);

    android_app* app_ = nullptr;
    EGLDisplay eglDisplay_ = EGL_NO_DISPLAY;
    EGLConfig eglConfig_ = nullptr;
    EGLContext eglContext_ = EGL_NO_CONTEXT;
    EGLSurface eglSurface_ = EGL_NO_SURFACE;

    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId systemId_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace space_ = XR_NULL_HANDLE;
    XrSwapchain swapchains_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    uint32_t width_ = 0, height_ = 0;
    int64_t swapchainFormat_ = 0;
    std::vector<XrSwapchainImageOpenGLESKHR> images_[2];
    GLuint fbo_[8][2] = {};
    GLuint depthRb_[8][2] = {};
    int msaaSamples_ = 0;
    uint32_t acquiredImage_[2] = {0, 0};
    bool imageAcquired_ = false;

    std::vector<XrView> views_;
    XrViewState viewState_{XR_TYPE_VIEW_STATE};
    XrFrameState frameState_{XR_TYPE_FRAME_STATE};
    uint32_t viewCount_ = 0;

    XrActionSet actionSet_ = XR_NULL_HANDLE;
    XrAction moveAction_ = XR_NULL_HANDLE;
    XrAction triggerAction_ = XR_NULL_HANDLE;
    XrAction squeezeAction_ = XR_NULL_HANDLE;
    XrAction aAction_ = XR_NULL_HANDLE;
    XrAction bAction_ = XR_NULL_HANDLE;
    XrAction menuAction_ = XR_NULL_HANDLE;
    XrAction hapticAction_ = XR_NULL_HANDLE;
    XrAction poseAction_ = XR_NULL_HANDLE;
    XrAction eyeGazeAction_ = XR_NULL_HANDLE;
    XrPath handPaths_[2] = {XR_NULL_PATH, XR_NULL_PATH};
    XrSpace handSpaces_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    XrSpace eyeGazeSpace_ = XR_NULL_HANDLE;
    XrInput input_;
    bool prevA_[2] = {false, false};
    bool prevB_[2] = {false, false};
    bool prevMenu_[2] = {false, false};
    bool prevPinch_[2] = {false, false};

    // Hand tracking & eye gaze extension state
    bool handTrackingEnabled_ = false;
    bool eyeGazeEnabled_ = false;
    PFN_xrCreateHandTrackerEXT xrCreateHandTrackerEXT_ = nullptr;
    PFN_xrDestroyHandTrackerEXT xrDestroyHandTrackerEXT_ = nullptr;
    PFN_xrLocateHandJointsEXT xrLocateHandJointsEXT_ = nullptr;
    XrHandTrackerEXT handTrackers_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};

    bool sessionRunning_ = false;
    bool exitRequested_ = false;
    bool initialized_ = false;
    bool actionsAttached_ = false;
    int64_t lastLogMs_ = 0;
};
