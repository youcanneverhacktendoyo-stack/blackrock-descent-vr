#include "xr_app.h"
#include <android/log.h>
#include <unistd.h>
#include <cstring>
#include <cstdio>
#include <ctime>

#define LOG_TAG "BlackrockXR"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {
double nowSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

const char* resultName(XrResult r) {
    static char buf[48];
    snprintf(buf, sizeof(buf), "XrResult(%d)", (int)r);
    return buf;
}

#define XR_TRY(expr, what)                                                        \
    do {                                                                          \
        XrResult _r = (expr);                                                     \
        if (XR_FAILED(_r)) {                                                      \
            LOGE("%s failed: %s", what, resultName(_r));                          \
            return false;                                                         \
        }                                                                         \
    } while (0)

bool hasExtension(const std::vector<XrExtensionProperties>& exts, const char* name) {
    for (const auto& e : exts) {
        if (strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}
}  // namespace

void XrApp::onAppCmd(android_app* app, int32_t cmd) {
    auto* self = static_cast<XrApp*>(app->userData);
    if (!self) return;
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            LOGI("Native window created");
            break;
        case APP_CMD_TERM_WINDOW:
            LOGI("Native window destroyed");
            break;
        case APP_CMD_PAUSE:
            LOGI("APP_CMD_PAUSE");
            break;
        case APP_CMD_RESUME:
            LOGI("APP_CMD_RESUME");
            break;
        case APP_CMD_DESTROY:
            LOGI("APP_CMD_DESTROY");
            self->exitRequested_ = true;
            break;
        case APP_CMD_LOW_MEMORY:
            LOGW("Low memory");
            break;
        default:
            break;
    }
}

bool XrApp::init(android_app* app) {
    app_ = app;
    app->userData = this;
    app->onAppCmd = onAppCmd;

    // Loader initialization requires the Android VM/context.
    auto xrGetInstanceProcAddrFn =
        (PFN_xrGetInstanceProcAddr)xrGetInstanceProcAddr;
    PFN_xrInitializeLoaderKHR initializeLoader = nullptr;
    if (XR_FAILED(xrGetInstanceProcAddrFn(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                          (PFN_xrVoidFunction*)&initializeLoader)) ||
        !initializeLoader) {
        LOGE("xrInitializeLoaderKHR not found");
        return false;
    }
    XrLoaderInitInfoAndroidKHR loaderInfo{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loaderInfo.applicationVM = app->activity->vm;
    loaderInfo.applicationContext = app->activity->clazz;
    XR_TRY(initializeLoader((XrLoaderInitInfoBaseHeaderKHR*)&loaderInfo), "xrInitializeLoaderKHR");

    uint32_t extCount = 0;
    XR_TRY(xrEnumerateInstanceExtensionProperties(nullptr, 0, &extCount, nullptr), "enum ext count");
    std::vector<XrExtensionProperties> exts(extCount, {XR_TYPE_EXTENSION_PROPERTIES});
    XR_TRY(xrEnumerateInstanceExtensionProperties(nullptr, extCount, &extCount, exts.data()), "enum exts");
    LOGI("OpenXR runtime extensions: %u", extCount);
    if (!hasExtension(exts, XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME)) {
        LOGE("XR_KHR_android_create_instance missing");
        return false;
    }
    if (!hasExtension(exts, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME)) {
        LOGE("XR_KHR_opengles2_enable missing");
        return false;
    }
    bool hasThreadSettings = hasExtension(exts, XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
    handTrackingEnabled_ = hasExtension(exts, XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    eyeGazeEnabled_ = hasExtension(exts, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
    LOGI("ext thread=%d handTracking=%d eyeGaze=%d",
         hasThreadSettings, handTrackingEnabled_, eyeGazeEnabled_);

    std::vector<const char*> enabled = {
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
        XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
    };
    if (hasThreadSettings) enabled.push_back(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
    if (handTrackingEnabled_) enabled.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    if (eyeGazeEnabled_) enabled.push_back(XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);

    XrInstanceCreateInfoAndroidKHR androidInfo{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    androidInfo.applicationVM = app->activity->vm;
    androidInfo.applicationActivity = app->activity->clazz;

    XrApplicationInfo appInfo{};
    strcpy(appInfo.applicationName, "Blackrock Descent");
    appInfo.applicationVersion = 1;
    strcpy(appInfo.engineName, "Blackrock Native Engine");
    appInfo.engineVersion = 1;
    appInfo.apiVersion = XR_CURRENT_API_VERSION;

    XrInstanceCreateInfo createInfo{XR_TYPE_INSTANCE_CREATE_INFO};
    createInfo.next = &androidInfo;
    createInfo.createFlags = 0;
    createInfo.applicationInfo = appInfo;
    createInfo.enabledApiLayerCount = 0;
    createInfo.enabledExtensionCount = (uint32_t)enabled.size();
    createInfo.enabledExtensionNames = enabled.data();
    XR_TRY(xrCreateInstance(&createInfo, &instance_), "xrCreateInstance");
    LOGI("Instance created");

    XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR_TRY(xrGetSystem(instance_, &systemInfo, &systemId_), "xrGetSystem");

    if (!createEgl()) return false;

    uint32_t vendorId = 0, systemNameLen = 0;
    XrSystemProperties sysProps{XR_TYPE_SYSTEM_PROPERTIES};
    if (XR_SUCCEEDED(xrGetSystemProperties(instance_, systemId_, &sysProps))) {
        vendorId = sysProps.vendorId;
        systemNameLen = (uint32_t)strlen(sysProps.systemName);
        LOGI("System vendor=%u name=%s maxSwapchain=%ux%u",
             vendorId, sysProps.systemName,
             sysProps.graphicsProperties.maxSwapchainImageWidth,
             sysProps.graphicsProperties.maxSwapchainImageHeight);
        LOGI("Orientation tracking=%d position tracking=%d",
             sysProps.trackingProperties.orientationTracking,
             sysProps.trackingProperties.positionTracking);
    }

    if (!createSession()) return false;
    if (!createSwapchain()) return false;
    if (!createActions()) return false;

    initialized_ = true;
    lastLogMs_ = (int64_t)(nowSeconds() * 1000);
    return true;
}

bool XrApp::createEgl() {
    PFN_xrGetOpenGLESGraphicsRequirementsKHR getRequirements = nullptr;
    XR_TRY(xrGetInstanceProcAddr(instance_, "xrGetOpenGLESGraphicsRequirementsKHR",
                                 (PFN_xrVoidFunction*)&getRequirements),
           "get GLES requirements fn");
    XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR_TRY(getRequirements(instance_, systemId_, &req), "xrGetOpenGLESGraphicsRequirementsKHR");
    LOGI("GLES requirements: min %u.%u max %u.%u",
         XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
         XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));

    eglDisplay_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (eglDisplay_ == EGL_NO_DISPLAY) { LOGE("eglGetDisplay failed"); return false; }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(eglDisplay_, &major, &minor)) { LOGE("eglInitialize failed"); return false; }
    LOGI("EGL %d.%d", major, minor);

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 0,
        EGL_NONE
    };
    EGLint numConfigs = 0;
    if (!eglChooseConfig(eglDisplay_, configAttribs, &eglConfig_, 1, &numConfigs) || numConfigs < 1) {
        LOGE("eglChooseConfig failed");
        return false;
    }
    const EGLint contextAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    eglContext_ = eglCreateContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, contextAttribs);
    if (eglContext_ == EGL_NO_CONTEXT) { LOGE("eglCreateContext failed 0x%x", eglGetError()); return false; }
    const EGLint pbAttribs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    eglSurface_ = eglCreatePbufferSurface(eglDisplay_, eglConfig_, pbAttribs);
    if (eglSurface_ == EGL_NO_SURFACE) { LOGE("eglCreatePbufferSurface failed"); return false; }
    if (!eglMakeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_)) {
        LOGE("eglMakeCurrent failed 0x%x", eglGetError());
        return false;
    }
    LOGI("GLES version: %s | renderer: %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    return true;
}

bool XrApp::createSession() {
    XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    binding.display = eglDisplay_;
    binding.config = eglConfig_;
    binding.context = eglContext_;
    XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
    sessionInfo.next = &binding;
    sessionInfo.systemId = systemId_;
    XR_TRY(xrCreateSession(instance_, &sessionInfo, &session_), "xrCreateSession");
    LOGI("Session created");

    XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    spaceInfo.poseInReferenceSpace.orientation.w = 1.f;
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    XrResult r = xrCreateReferenceSpace(session_, &spaceInfo, &space_);
    if (XR_FAILED(r)) {
        LOGW("STAGE space unavailable (%s), falling back to LOCAL", resultName(r));
        spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        XR_TRY(xrCreateReferenceSpace(session_, &spaceInfo, &space_), "xrCreateReferenceSpace LOCAL");
    } else {
        LOGI("STAGE space created");
    }

    createHandTrackers();
    return true;
}

void XrApp::createHandTrackers() {
    if (handTrackingEnabled_) {
        XrSystemHandTrackingPropertiesEXT htProps{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
        XrSystemProperties sysProps{XR_TYPE_SYSTEM_PROPERTIES};
        sysProps.next = &htProps;
        if (XR_SUCCEEDED(xrGetSystemProperties(instance_, systemId_, &sysProps)) &&
            htProps.supportsHandTracking) {
            xrGetInstanceProcAddr(instance_, "xrCreateHandTrackerEXT",
                                  (PFN_xrVoidFunction*)&xrCreateHandTrackerEXT_);
            xrGetInstanceProcAddr(instance_, "xrDestroyHandTrackerEXT",
                                  (PFN_xrVoidFunction*)&xrDestroyHandTrackerEXT_);
            xrGetInstanceProcAddr(instance_, "xrLocateHandJointsEXT",
                                  (PFN_xrVoidFunction*)&xrLocateHandJointsEXT_);
            if (xrCreateHandTrackerEXT_ && xrLocateHandJointsEXT_) {
                for (int i = 0; i < 2; ++i) {
                    XrHandTrackerCreateInfoEXT ci{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
                    ci.hand = (i == 0) ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
                    ci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
                    XrResult r = xrCreateHandTrackerEXT_(session_, &ci, &handTrackers_[i]);
                    if (XR_FAILED(r)) {
                        LOGW("xrCreateHandTrackerEXT %d failed: %s", i, resultName(r));
                    } else {
                        LOGI("Hand tracker %d created", i);
                    }
                }
            } else {
                handTrackingEnabled_ = false;
            }
        } else {
            LOGW("System does not report supportsHandTracking");
            handTrackingEnabled_ = false;
        }
    }
    if (eyeGazeEnabled_) {
        XrSystemEyeGazeInteractionPropertiesEXT egProps{XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT};
        XrSystemProperties sysProps{XR_TYPE_SYSTEM_PROPERTIES};
        sysProps.next = &egProps;
        if (XR_SUCCEEDED(xrGetSystemProperties(instance_, systemId_, &sysProps)) &&
            egProps.supportsEyeGazeInteraction) {
            LOGI("Eye gaze interaction supported!");
        } else {
            LOGW("System does not report supportsEyeGazeInteraction");
            eyeGazeEnabled_ = false;
        }
    }
}

bool XrApp::createSwapchain() {
    uint32_t viewCount = 0;
    XR_TRY(xrEnumerateViewConfigurationViews(instance_, systemId_,
                                             XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                             0, &viewCount, nullptr), "enum view count");
    std::vector<XrViewConfigurationView> configs(viewCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    XR_TRY(xrEnumerateViewConfigurationViews(instance_, systemId_,
                                             XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                             viewCount, &viewCount, configs.data()), "enum views");
    if (viewCount < 2) { LOGE("Need stereo views, got %u", viewCount); return false; }
    width_ = configs[0].recommendedImageRectWidth;
    height_ = configs[0].recommendedImageRectHeight;
    LOGI("Recommended eye size %ux%u, max %ux%u", width_, height_,
         configs[0].maxImageRectWidth, configs[0].maxImageRectHeight);

    uint32_t formatCount = 0;
    XR_TRY(xrEnumerateSwapchainFormats(session_, 0, &formatCount, nullptr), "enum formats");
    std::vector<int64_t> formats(formatCount);
    XR_TRY(xrEnumerateSwapchainFormats(session_, formatCount, &formatCount, formats.data()), "enum formats 2");
    int64_t chosen = 0;
    for (int64_t f : formats) {
        if (f == (int64_t)GL_RGBA8) { chosen = f; break; }
    }
    if (!chosen) {
        for (int64_t f : formats) {
            if (f == (int64_t)GL_SRGB8_ALPHA8) { chosen = f; break; }
        }
    }
    if (!chosen) {
        chosen = formats.empty() ? (int64_t)GL_RGBA8 : formats[0];
        LOGW("Falling back to swapchain format %lld", (long long)chosen);
    }
    swapchainFormat_ = chosen;

    // Per-eye GL_TEXTURE_2D swapchains + Adreno tile-memory GL_EXT_multisampled_render_to_texture (zero blit, both eyes guaranteed!)
    using PFN_glFramebufferTexture2DMultisampleEXT = void (*)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
    using PFN_glRenderbufferStorageMultisampleEXT = void (*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    auto fnTex2DMS = (PFN_glFramebufferTexture2DMultisampleEXT)eglGetProcAddress("glFramebufferTexture2DMultisampleEXT");
    auto fnRbMS = (PFN_glRenderbufferStorageMultisampleEXT)eglGetProcAddress("glRenderbufferStorageMultisampleEXT");
    int reqSamples = (fnTex2DMS && fnRbMS) ? 4 : 1;

    for (int eye = 0; eye < 2; ++eye) {
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        info.format = chosen;
        info.sampleCount = 1;
        info.width = width_;
        info.height = height_;
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        XR_TRY(xrCreateSwapchain(session_, &info, &swapchains_[eye]), "xrCreateSwapchain");

        uint32_t imageCount = 0;
        XR_TRY(xrEnumerateSwapchainImages(swapchains_[eye], 0, &imageCount, nullptr), "enum swapchain images");
        images_[eye].assign(imageCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        XR_TRY(xrEnumerateSwapchainImages(swapchains_[eye], imageCount, &imageCount,
                                          (XrSwapchainImageBaseHeader*)images_[eye].data()),
               "enum swapchain images 2");
        if (eye == 0) LOGI("Per-eye swapchains ready: images=%u, format=0x%llx", imageCount, (long long)chosen);

        for (uint32_t i = 0; i < imageCount && i < 8; ++i) {
            glGenFramebuffers(1, &fbo_[i][eye]);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i][eye]);
            glGenRenderbuffers(1, &depthRb_[i][eye]);
            glBindRenderbuffer(GL_RENDERBUFFER, depthRb_[i][eye]);
            if (reqSamples >= 2) {
                fnTex2DMS(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, images_[eye][i].image, 0, reqSamples);
                fnRbMS(GL_RENDERBUFFER, reqSamples, GL_DEPTH_COMPONENT24, width_, height_);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb_[i][eye]);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                    reqSamples = 1;
                }
            }
            if (reqSamples == 1) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, images_[eye][i].image, 0);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width_, height_);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb_[i][eye]);
            }
            GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (status != GL_FRAMEBUFFER_COMPLETE) {
                LOGE("FBO incomplete image %u eye %d: 0x%x", i, eye, status);
                return false;
            }
        }
    }
    msaaSamples_ = reqSamples;
    LOGI("Tile-memory MSAA enabled: %dx (%ux%u per eye)", msaaSamples_, width_, height_);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    views_.assign(2, {XR_TYPE_VIEW});
    return true;
}

bool XrApp::createActions() {
    XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(setInfo.actionSetName, "gameplay");
    strcpy(setInfo.localizedActionSetName, "Gameplay");
    setInfo.priority = 0;
    XR_TRY(xrCreateActionSet(instance_, &setInfo, &actionSet_), "xrCreateActionSet");

    XR_TRY(xrStringToPath(instance_, "/user/hand/left", &handPaths_[0]), "path left");
    XR_TRY(xrStringToPath(instance_, "/user/hand/right", &handPaths_[1]), "path right");

    auto makeAction = [&](const char* name, const char* localized, XrActionType type, XrAction* out) {
        XrActionCreateInfo ci{XR_TYPE_ACTION_CREATE_INFO};
        strcpy(ci.actionName, name);
        strcpy(ci.localizedActionName, localized);
        ci.actionType = type;
        ci.countSubactionPaths = 2;
        ci.subactionPaths = handPaths_;
        XrResult r = xrCreateAction(actionSet_, &ci, out);
        if (XR_FAILED(r)) LOGE("xrCreateAction %s failed: %s", name, resultName(r));
        return XR_SUCCEEDED(r);
    };

    if (!makeAction("move", "Move", XR_ACTION_TYPE_VECTOR2F_INPUT, &moveAction_)) return false;
    if (!makeAction("brake", "Brake", XR_ACTION_TYPE_FLOAT_INPUT, &triggerAction_)) return false;
    if (!makeAction("grip", "Grip", XR_ACTION_TYPE_FLOAT_INPUT, &squeezeAction_)) return false;
    if (!makeAction("jump", "Jump", XR_ACTION_TYPE_BOOLEAN_INPUT, &aAction_)) return false;
    if (!makeAction("action_b", "Action B", XR_ACTION_TYPE_BOOLEAN_INPUT, &bAction_)) return false;
    if (!makeAction("menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT, &menuAction_)) return false;
    if (!makeAction("haptic", "Haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, &hapticAction_)) return false;
    if (!makeAction("pose", "Pose", XR_ACTION_TYPE_POSE_INPUT, &poseAction_)) return false;
    if (eyeGazeEnabled_) {
        XrActionCreateInfo ci{XR_TYPE_ACTION_CREATE_INFO};
        strcpy(ci.actionName, "eye_gaze");
        strcpy(ci.localizedActionName, "Eye Gaze");
        ci.actionType = XR_ACTION_TYPE_POSE_INPUT;
        ci.countSubactionPaths = 0;
        ci.subactionPaths = nullptr;
        XrResult r = xrCreateAction(actionSet_, &ci, &eyeGazeAction_);
        if (XR_FAILED(r)) {
            LOGW("eye_gaze action failed: %s", resultName(r));
            eyeGazeEnabled_ = false;
        }
    }

    auto path = [&](const char* p) {
        XrPath out = XR_NULL_PATH;
        xrStringToPath(instance_, p, &out);
        return out;
    };

    // PICO 4 / PICO 4 Ultra profile, with Oculus Touch and simple controller fallbacks.
    struct BindingDef { XrAction action; const char* path; };
    std::vector<BindingDef> pico = {
        {moveAction_, "/user/hand/left/input/thumbstick"},
        {moveAction_, "/user/hand/right/input/thumbstick"},
        {triggerAction_, "/user/hand/left/input/trigger/value"},
        {triggerAction_, "/user/hand/right/input/trigger/value"},
        {squeezeAction_, "/user/hand/left/input/squeeze/value"},
        {squeezeAction_, "/user/hand/right/input/squeeze/value"},
        {aAction_, "/user/hand/right/input/a/click"},
        {aAction_, "/user/hand/left/input/x/click"},
        {bAction_, "/user/hand/right/input/b/click"},
        {bAction_, "/user/hand/left/input/y/click"},
        {menuAction_, "/user/hand/left/input/menu/click"},
        {menuAction_, "/user/hand/right/input/menu/click"},
        {poseAction_, "/user/hand/left/input/aim/pose"},
        {poseAction_, "/user/hand/right/input/aim/pose"},
        {hapticAction_, "/user/hand/left/output/haptic"},
        {hapticAction_, "/user/hand/right/output/haptic"},
    };
    std::vector<BindingDef> oculus = {
        {moveAction_, "/user/hand/left/input/thumbstick"},
        {moveAction_, "/user/hand/right/input/thumbstick"},
        {triggerAction_, "/user/hand/left/input/trigger/value"},
        {triggerAction_, "/user/hand/right/input/trigger/value"},
        {squeezeAction_, "/user/hand/left/input/squeeze/value"},
        {squeezeAction_, "/user/hand/right/input/squeeze/value"},
        {aAction_, "/user/hand/right/input/a/click"},
        {aAction_, "/user/hand/left/input/x/click"},
        {bAction_, "/user/hand/right/input/b/click"},
        {bAction_, "/user/hand/left/input/y/click"},
        {menuAction_, "/user/hand/left/input/menu/click"},
        {poseAction_, "/user/hand/left/input/aim/pose"},
        {poseAction_, "/user/hand/right/input/aim/pose"},
        {hapticAction_, "/user/hand/left/output/haptic"},
        {hapticAction_, "/user/hand/right/output/haptic"},
    };
    std::vector<BindingDef> simple = {
        {aAction_, "/user/hand/left/input/select/click"},
        {aAction_, "/user/hand/right/input/select/click"},
        {menuAction_, "/user/hand/left/input/menu/click"},
        {menuAction_, "/user/hand/right/input/menu/click"},
        {poseAction_, "/user/hand/left/input/aim/pose"},
        {poseAction_, "/user/hand/right/input/aim/pose"},
        {hapticAction_, "/user/hand/left/output/haptic"},
        {hapticAction_, "/user/hand/right/output/haptic"},
    };

    auto suggest = [&](const char* profilePath, const std::vector<BindingDef>& defs, bool required) {
        XrPath profile = path(profilePath);
        std::vector<XrActionSuggestedBinding> bindings;
        bindings.reserve(defs.size());
        for (auto& d : defs) bindings.push_back({d.action, path(d.path)});
        XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        s.interactionProfile = profile;
        s.countSuggestedBindings = (uint32_t)bindings.size();
        s.suggestedBindings = bindings.data();
        XrResult r = xrSuggestInteractionProfileBindings(instance_, &s);
        if (XR_FAILED(r)) {
            if (required) LOGW("Profile %s unsupported: %s", profilePath, resultName(r));
            return false;
        }
        LOGI("Bindings suggested for %s", profilePath);
        return true;
    };

    bool bound = suggest("/interaction_profiles/bytedance/pico4_controller", pico, true);
    if (!bound) bound = suggest("/interaction_profiles/oculus/touch_controller", oculus, true);
    if (!bound) bound = suggest("/interaction_profiles/khr/simple_controller", simple, true);
    LOGI("Controller profile bound: %d", bound);
    if (eyeGazeEnabled_ && eyeGazeAction_) {
        std::vector<BindingDef> gazeDef = {
            {eyeGazeAction_, "/user/eyes_ext/input/gaze_ext/pose"},
        };
        if (!suggest("/interaction_profiles/ext/eye_gaze_interaction", gazeDef, false)) {
            eyeGazeEnabled_ = false;
        }
    }

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &actionSet_;
    XR_TRY(xrAttachSessionActionSets(session_, &attach), "xrAttachSessionActionSets");
    actionsAttached_ = true;

    for (int i = 0; i < 2; ++i) {
        XrActionSpaceCreateInfo spaceInfo{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        spaceInfo.action = poseAction_;
        spaceInfo.subactionPath = handPaths_[i];
        spaceInfo.poseInActionSpace.orientation.w = 1.f;
        XrResult r = xrCreateActionSpace(session_, &spaceInfo, &handSpaces_[i]);
        if (XR_FAILED(r)) LOGW("hand space %d failed: %s", i, resultName(r));
    }
    if (eyeGazeEnabled_ && eyeGazeAction_) {
        XrActionSpaceCreateInfo gInfo{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        gInfo.action = eyeGazeAction_;
        gInfo.poseInActionSpace.orientation.w = 1.0f;
        XrResult r = xrCreateActionSpace(session_, &gInfo, &eyeGazeSpace_);
        if (XR_FAILED(r)) {
            LOGW("eyeGazeSpace failed: %s", resultName(r));
            eyeGazeEnabled_ = false;
        } else {
            LOGI("Eye gaze action space ready");
        }
    }
    return true;
}

bool XrApp::update() {
    if (!initialized_) return false;

    for (;;) {
        int events = 0;
        void* source = nullptr;
        int ident = ALooper_pollOnce(0, nullptr, &events, &source);
        if (ident == ALOOPER_POLL_TIMEOUT) break;
        if (ident < 0) break;
        if (source) {
            auto* src = (android_poll_source*)source;
            if (src->process) src->process(app_, src);
        }
        if (app_->destroyRequested) {
            exitRequested_ = true;
            break;
        }
    }

    pollEvents();
    if (exitRequested_) return false;
    return true;
}

void XrApp::pollEvents() {
    for (;;) {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        XrResult r = xrPollEvent(instance_, &event);
        if (r == XR_EVENT_UNAVAILABLE) break;
        if (XR_FAILED(r)) { LOGE("xrPollEvent failed %s", resultName(r)); break; }
        if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            auto* sc = (XrEventDataSessionStateChanged*)&event;
            LOGI("Session state -> %d", (int)sc->state);
            switch (sc->state) {
                case XR_SESSION_STATE_READY: {
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XrResult br = xrBeginSession(session_, &begin);
                    if (XR_SUCCEEDED(br)) {
                        sessionRunning_ = true;
                        LOGI("Session begun");
                    } else {
                        LOGE("xrBeginSession failed: %s", resultName(br));
                    }
                    break;
                }
                case XR_SESSION_STATE_STOPPING: {
                    if (sessionRunning_) {
                        xrEndSession(session_);
                        sessionRunning_ = false;
                        LOGI("Session ended");
                    }
                    break;
                }
                case XR_SESSION_STATE_EXITING:
                case XR_SESSION_STATE_LOSS_PENDING:
                    exitRequested_ = true;
                    break;
                default:
                    break;
            }
        } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            LOGW("Instance loss pending");
            exitRequested_ = true;
        }
    }
}

void XrApp::readInput() {
    for (int i = 0; i < 2; ++i) {
        input_.aPressed[i] = input_.bPressed[i] = input_.menuPressed[i] = false;
    }
    input_.anyPressed = false;
    if (!sessionRunning_ || !actionsAttached_) return;

    XrActiveActionSet active{actionSet_, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    XrResult r = xrSyncActions(session_, &sync);
    if (XR_FAILED(r)) return;

    auto stateInfo = [&](XrAction action, int hand) {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = action;
        info.subactionPath = handPaths_[hand];
        return info;
    };

    for (int hand = 0; hand < 2; ++hand) {
        XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
        auto info = stateInfo(moveAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateVector2f(session_, &info, &stick)) && stick.isActive) {
            input_.stick[hand] = {stick.currentState.x, stick.currentState.y};
        } else {
            input_.stick[hand] = {0, 0};
        }

        XrActionStateFloat trigger{XR_TYPE_ACTION_STATE_FLOAT};
        info = stateInfo(triggerAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateFloat(session_, &info, &trigger)) && trigger.isActive) {
            input_.trigger[hand] = trigger.currentState;
        } else {
            input_.trigger[hand] = 0;
        }

        XrActionStateFloat grip{XR_TYPE_ACTION_STATE_FLOAT};
        info = stateInfo(squeezeAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateFloat(session_, &info, &grip)) && grip.isActive) {
            input_.squeeze[hand] = grip.currentState;
        } else {
            input_.squeeze[hand] = 0;
        }

        XrActionStateBoolean a{XR_TYPE_ACTION_STATE_BOOLEAN};
        info = stateInfo(aAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateBoolean(session_, &info, &a)) && a.isActive) {
            bool pressed = a.currentState != XR_FALSE;
            input_.a[hand] = pressed;
            if (pressed && !prevA_[hand]) { input_.aPressed[hand] = true; input_.anyPressed = true; }
            prevA_[hand] = pressed;
        } else {
            input_.a[hand] = false;
            prevA_[hand] = false;
        }

        XrActionStateBoolean b{XR_TYPE_ACTION_STATE_BOOLEAN};
        info = stateInfo(bAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateBoolean(session_, &info, &b)) && b.isActive) {
            bool pressed = b.currentState != XR_FALSE;
            input_.b[hand] = pressed;
            if (pressed && !prevB_[hand]) { input_.bPressed[hand] = true; input_.anyPressed = true; }
            prevB_[hand] = pressed;
        } else {
            input_.b[hand] = false;
            prevB_[hand] = false;
        }

        XrActionStateBoolean menu{XR_TYPE_ACTION_STATE_BOOLEAN};
        info = stateInfo(menuAction_, hand);
        if (XR_SUCCEEDED(xrGetActionStateBoolean(session_, &info, &menu)) && menu.isActive) {
            bool pressed = menu.currentState != XR_FALSE;
            input_.menu[hand] = pressed;
            if (pressed && !prevMenu_[hand]) { input_.menuPressed[hand] = true; input_.anyPressed = true; }
            prevMenu_[hand] = pressed;
        } else {
            input_.menu[hand] = false;
            prevMenu_[hand] = false;
        }
    }

    int64_t now = (int64_t)(nowSeconds() * 1000);
    if (now - lastLogMs_ > 5000 && (input_.trigger[0] > 0.2f || input_.stick[0].x != 0 ||
                                    input_.stick[1].x != 0 || input_.anyPressed)) {
        LOGI("input L stick %.2f,%.2f trig %.2f | R stick %.2f,%.2f trig %.2f | press %d",
             input_.stick[0].x, input_.stick[0].y, input_.trigger[0],
             input_.stick[1].x, input_.stick[1].y, input_.trigger[1], input_.anyPressed);
        lastLogMs_ = now;
    }
}

void XrApp::readHandsAndEye() {
    for (int i = 0; i < 2; ++i) {
        input_.hand[i].tracked = false;
        input_.hand[i].pinchPressed = false;
        input_.hand[i].pinch = 0.0f;
        input_.hand[i].fist = 0.0f;
    }
    input_.eye.valid = false;
    if (!sessionRunning_ || frameState_.predictedDisplayTime <= 0) return;

    // 1. OpenXR Hand Tracking (26 joints per hand)
    if (handTrackingEnabled_ && xrLocateHandJointsEXT_) {
        for (int i = 0; i < 2; ++i) {
            if (!handTrackers_[i]) continue;
            XrHandJointsLocateInfoEXT locateInfo{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
            locateInfo.baseSpace = space_;
            locateInfo.time = frameState_.predictedDisplayTime;
            XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
            XrHandJointLocationsEXT locations{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
            locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
            locations.jointLocations = joints;
            if (XR_SUCCEEDED(xrLocateHandJointsEXT_(handTrackers_[i], &locateInfo, &locations)) &&
                locations.isActive) {
                auto validPos = [&](int j) {
                    return (joints[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
                };
                if (validPos(XR_HAND_JOINT_PALM_EXT)) {
                    auto toV = [&](int j) -> Vec3 {
                        return {joints[j].pose.position.x, joints[j].pose.position.y,
                                joints[j].pose.position.z};
                    };
                    Vec3 palm = toV(XR_HAND_JOINT_PALM_EXT);
                    Vec3 wrist = validPos(XR_HAND_JOINT_WRIST_EXT) ? toV(XR_HAND_JOINT_WRIST_EXT) : palm;
                    input_.hand[i].tracked = true;
                    input_.hand[i].palmPos = palm;
                    input_.hand[i].wristPos = wrist;

                    if (validPos(XR_HAND_JOINT_THUMB_TIP_EXT) && validPos(XR_HAND_JOINT_INDEX_TIP_EXT)) {
                        float d = length(toV(XR_HAND_JOINT_THUMB_TIP_EXT) - toV(XR_HAND_JOINT_INDEX_TIP_EXT));
                        float p = clampf((0.066f - d) / (0.066f - 0.024f), 0.0f, 1.0f);
                        input_.hand[i].pinch = p;
                        bool down = p > 0.58f;
                        if (down && !prevPinch_[i]) {
                            input_.hand[i].pinchPressed = true;
                            input_.anyPressed = true;
                        }
                        prevPinch_[i] = down;
                    } else {
                        prevPinch_[i] = false;
                    }

                    if (validPos(XR_HAND_JOINT_MIDDLE_TIP_EXT) && validPos(XR_HAND_JOINT_RING_TIP_EXT) &&
                        validPos(XR_HAND_JOINT_LITTLE_TIP_EXT)) {
                        float dm = length(toV(XR_HAND_JOINT_MIDDLE_TIP_EXT) - palm);
                        float dr = length(toV(XR_HAND_JOINT_RING_TIP_EXT) - palm);
                        float dl = length(toV(XR_HAND_JOINT_LITTLE_TIP_EXT) - palm);
                        float avg = (dm + dr + dl) / 3.0f;
                        input_.hand[i].fist = clampf((0.105f - avg) / (0.105f - 0.055f), 0.0f, 1.0f);
                    }
                }
            } else {
                prevPinch_[i] = false;
            }
        }
    }

    // 2. OpenXR Eye Gaze Interaction
    if (eyeGazeEnabled_ && eyeGazeSpace_) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (XR_SUCCEEDED(xrLocateSpace(eyeGazeSpace_, space_, frameState_.predictedDisplayTime, &loc)) &&
            (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
            Quat gq{loc.pose.orientation.x, loc.pose.orientation.y,
                    loc.pose.orientation.z, loc.pose.orientation.w};
            gq = quatNormalize(gq);
            Vec3 gDir = normalize(quatRotate(gq, {0, 0, -1}));
            input_.eye.valid = true;
            input_.eye.origin = {loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
            input_.eye.dir = gDir;

            if (viewCount_ >= 2) {
                Quat qa{views_[0].pose.orientation.x, views_[0].pose.orientation.y,
                        views_[0].pose.orientation.z, views_[0].pose.orientation.w};
                Quat qb{views_[1].pose.orientation.x, views_[1].pose.orientation.y,
                        views_[1].pose.orientation.z, views_[1].pose.orientation.w};
                Quat hq = quatNormalize(quatSlerp(quatNormalize(qa), quatNormalize(qb), 0.5f));
                Vec3 localDir = normalize(quatRotate(quatConj(hq), gDir));
                input_.eye.relYaw = std::atan2(localDir.x, std::max(0.15f, -localDir.z));
                input_.eye.relPitch = std::asin(clampf(localDir.y, -1.0f, 1.0f));
            }
        }
    }
}

bool XrApp::beginFrame() {
    if (!sessionRunning_) return false;
    frameState_ = {XR_TYPE_FRAME_STATE};
    XrResult r = xrWaitFrame(session_, nullptr, &frameState_);
    if (XR_FAILED(r)) { LOGE("xrWaitFrame %s", resultName(r)); return false; }
    r = xrBeginFrame(session_, nullptr);
    if (XR_FAILED(r)) { LOGE("xrBeginFrame %s", resultName(r)); return false; }

    XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
    locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locate.displayTime = frameState_.predictedDisplayTime;
    locate.space = space_;
    viewState_ = {XR_TYPE_VIEW_STATE};
    uint32_t count = 0;
    r = xrLocateViews(session_, &locate, &viewState_, 2, &count, views_.data());
    if (XR_FAILED(r) || count < 2) {
        LOGE("xrLocateViews %s count=%u", resultName(r), count);
        xrEndFrame(session_, nullptr);
        return false;
    }
    viewCount_ = count;
    readInput();
    readHandsAndEye();

    for (int eye = 0; eye < 2; ++eye) {
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        r = xrAcquireSwapchainImage(swapchains_[eye], &acquire, &acquiredImage_[eye]);
        if (XR_FAILED(r)) {
            LOGE("xrAcquireSwapchainImage eye %d: %s", eye, resultName(r));
            if (eye == 1) xrReleaseSwapchainImage(swapchains_[0], nullptr);
            xrEndFrame(session_, nullptr);
            return false;
        }
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        r = xrWaitSwapchainImage(swapchains_[eye], &wait);
        if (XR_FAILED(r)) {
            LOGE("xrWaitSwapchainImage eye %d: %s", eye, resultName(r));
            for (int k = 0; k <= eye; ++k) xrReleaseSwapchainImage(swapchains_[k], nullptr);
            xrEndFrame(session_, nullptr);
            return false;
        }
    }
    imageAcquired_ = true;
    return true;
}

void XrApp::bindEye(int eye) {
    if (!imageAcquired_ || eye < 0 || eye > 1) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[acquiredImage_[eye]][eye]);
    glViewport(0, 0, width_, height_);
}

void XrApp::endEye(int eye) {
    if (!imageAcquired_ || eye < 0 || eye > 1) return;
    const GLenum disc = GL_DEPTH_ATTACHMENT;
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &disc);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void XrApp::endFrame() {
    if (!sessionRunning_) return;
    if (imageAcquired_) {
        for (int eye = 0; eye < 2; ++eye) {
            xrReleaseSwapchainImage(swapchains_[eye], nullptr);
        }
        imageAcquired_ = false;
    }

    XrCompositionLayerProjectionView projViews[2]{};
    for (uint32_t eye = 0; eye < viewCount_ && eye < 2; ++eye) {
        projViews[eye] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        projViews[eye].pose = views_[eye].pose;
        projViews[eye].fov = views_[eye].fov;
        projViews[eye].subImage.swapchain = swapchains_[eye];
        projViews[eye].subImage.imageArrayIndex = 0;
        projViews[eye].subImage.imageRect.offset = {0, 0};
        projViews[eye].subImage.imageRect.extent = {(int32_t)width_, (int32_t)height_};
    }
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projection.space = space_;
    projection.viewCount = viewCount_;
    projection.views = projViews;

    const XrCompositionLayerBaseHeader* layers[] = {
        (const XrCompositionLayerBaseHeader*)&projection};
    XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
    endInfo.displayTime = frameState_.predictedDisplayTime;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = 1;
    endInfo.layers = layers;
    XrResult r = xrEndFrame(session_, &endInfo);
    if (XR_FAILED(r)) LOGE("xrEndFrame %s", resultName(r));
}

void XrApp::vibrate(int hand, float amplitude, float seconds) {
    if (!sessionRunning_ || hand < 0 || hand > 1 || !hapticAction_) return;
    XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
    vibration.amplitude = clampf(amplitude, 0.0f, 1.0f);
    vibration.duration = (XrDuration)(seconds * 1e9);
    vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
    XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = hapticAction_;
    info.subactionPath = handPaths_[hand];
    xrApplyHapticFeedback(session_, &info, (XrHapticBaseHeader*)&vibration);
}

void XrApp::shutdown() {
    if (sessionRunning_) {
        xrEndSession(session_);
        sessionRunning_ = false;
    }
    for (auto& row : fbo_) {
        for (GLuint f : row) if (f) glDeleteFramebuffers(1, &f);
    }
    for (auto& row : depthRb_) {
        for (GLuint d : row) if (d) glDeleteRenderbuffers(1, &d);
    }
    for (int eye = 0; eye < 2; ++eye) {
        if (swapchains_[eye] != XR_NULL_HANDLE) {
            xrDestroySwapchain(swapchains_[eye]);
            swapchains_[eye] = XR_NULL_HANDLE;
        }
    }
    for (auto& s : handSpaces_) if (s) { xrDestroySpace(s); s = XR_NULL_HANDLE; }
    if (eyeGazeSpace_) { xrDestroySpace(eyeGazeSpace_); eyeGazeSpace_ = XR_NULL_HANDLE; }
    if (xrDestroyHandTrackerEXT_) {
        for (auto& ht : handTrackers_) if (ht) { xrDestroyHandTrackerEXT_(ht); ht = XR_NULL_HANDLE; }
    }
    if (space_ != XR_NULL_HANDLE) { xrDestroySpace(space_); space_ = XR_NULL_HANDLE; }
    if (actionSet_ != XR_NULL_HANDLE) { xrDestroyActionSet(actionSet_); actionSet_ = XR_NULL_HANDLE; }
    if (session_ != XR_NULL_HANDLE) { xrDestroySession(session_); session_ = XR_NULL_HANDLE; }
    if (instance_ != XR_NULL_HANDLE) { xrDestroyInstance(instance_); instance_ = XR_NULL_HANDLE; }
    if (eglDisplay_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (eglSurface_ != EGL_NO_SURFACE) eglDestroySurface(eglDisplay_, eglSurface_);
        if (eglContext_ != EGL_NO_CONTEXT) eglDestroyContext(eglDisplay_, eglContext_);
        eglTerminate(eglDisplay_);
        eglDisplay_ = EGL_NO_DISPLAY;
    }
}
