#pragma once
#include <GLES3/gl3.h>
#include "assets.h"
#include "gltf.h"
#include "game.h"
#include "xr_app.h"
#include <vector>
#include <string>

struct InstanceGroup {
    int mesh = -1;
    int chunk = 0;
    int count = 0;
    Bounds bounds;
    GLuint instVbo = 0;
    std::vector<GLuint> vaos;  // one per mesh part
};

struct Particle {
    Vec3 pos;
    Vec3 vel;
    float life = 0;
    float maxLife = 1;
    float size = 0.2f;
    Vec4 color{1, 1, 1, 1};
    int type = 0;
};

struct UiVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
};

struct UiBatch {
    GLuint tex = 0;
    int start = 0;
    int count = 0;
};

class Renderer {
public:
    bool init(const Assets& assets, const TrackData& track);
    void shutdown();
    void update(const Game& game, float time, const Mat4& headWorld);
    void renderShadowMap(const Game& game);
    void updateParticles(const Game& game, float dt);
    void updateTireTracks(const Game& game);
    void drawTireTracks(const Mat4& viewProj);
    void drawParticles(const Mat4& viewProj, const Mat4& viewMat);
    void renderEye(int eye, int width, int height, const XrView& view,
                   const Mat4& viewMat, const Mat4& projMat,
                   const Game& game, const Mat4& headWorld);
    void debugSaveEye(const char* dir);

private:
    bool compilePrograms();
    void loadTextures(const Assets& assets);
    void buildWorldInstances(const TrackData& track);
    void applyWorldAnimation(float time);
    void applyBikeAnimation(const Game& game, float time);
    void drawSky(const Mat4& invViewProj, const Vec3& camPos);
    void drawWorld(const Mat4& viewProj, const Vec3& camPos, const TrackData& track, int playerChunk);
    void drawBike(const Mat4& viewProj, const Vec3& camPos, const Mat4& bikeRoot, int bikeIndex);
    void drawHands(const Mat4& viewProj, const Vec3& camPos, const Game& game);
    void drawUi(const Mat4& viewProj);
    void drawVignette(float alpha);
    void drawOverlayTex(GLuint tex, float alpha, bool additive);
    void drawParts(const GpuMesh& mesh, const Mat4& model, const std::vector<GLuint>& overrideVaos,
                   bool instanced, int instanceCount);
    void setMaterial(const Material& mat, const Vec3& camPos);
    void bindMaterialTex(const Material& mat);
    void addUiQuad(GLuint tex, const Mat4& panel, float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, const Vec4& color);
    void addUiImage(const Mat4& panel, GLuint tex, float x, float y, float w, float h);
    void addUiText(const Mat4& panel, const std::string& text, float x, float y, float size,
                   const Vec4& color, int align);
    float textWidth(const std::string& text, float size) const;

    struct MatCache {
        float bright = 1.0f;
        float detail = 0.0f;
        bool castsShadow = true;
    };
    GltfAsset world_, bike_;
    std::vector<Mat4> wLocal_, wWorld_, bLocal_, bWorld_;
    std::vector<int> animatedWorldNodes_;
    std::vector<int> dynamicWorldRoots_;
    std::vector<int> dynamicMeshNodes_;
    std::vector<MatCache> worldMatCache_;
    std::vector<MatCache> bikeMatCache_;
    int bikeAnimSteer_ = -1, bikeAnimFork_ = -1, bikeAnimWheel_ = -1;
    int bikeAnimBrakeR_ = -1, bikeAnimBrakeL_ = -1, bikeAnimIdle_ = -1;
    std::vector<UiVertex> particleVerts_;
    std::vector<InstanceGroup> groups_;
    int frameWidth_ = 0, frameHeight_ = 0;

    GLuint progLit_ = 0, progLitInst_ = 0, progSky_ = 0, progUi_ = 0, progOverlay_ = 0, progDebug_ = 0;
    GLuint progDepth_ = 0, progDepthInst_ = 0, progParticle_ = 0;
    GLuint shadowFbo_ = 0, shadowTex_ = 0;
    int shadowSize_ = 2048;
    Mat4 lightVP_;
    GLuint skyTex_ = 0, fontTex_ = 0, logoTex_ = 0, helpTex_ = 0, panelTex_ = 0;
    GLuint gloveTex_ = 0;
    GLuint gloveVao_ = 0, gloveVbo_ = 0, gloveEbo_ = 0;
    GLuint guideHudTex_ = 0, vignetteTex_ = 0, speedTex_ = 0, whiteTex_ = 0, tireTex_ = 0;
    GLuint skyVao_ = 0, skyVbo_ = 0, overlayVao_ = 0, overlayVbo_ = 0;
    GLuint particleVao_ = 0, particleVbo_ = 0;
    GLuint particleTex_[5] = {};
    std::vector<Particle> particles_;
    int prevParticlePhase_ = 0;
    bool prevGrounded_ = true;
    float particleAccum_ = 0;
    float dustAccum_ = 0;
    float streakAccum_ = 0;
    float leafAccum_ = 0;
    float lastUpdateTime_ = -1;
    int skyMode_ = 0;
    float skyTime_ = 0.0f;
    Vec3 headlightPos_{0, 0, 0};
    Vec3 headlightDir_{0, 0, -1};
    float headlightOn_ = 0.0f;
    GLuint tireVao_ = 0, tireVbo_ = 0;
    std::vector<UiVertex> tireVerts_;
    Vec3 lastTirePos_{0, 0, 0};
    Vec3 lastTireRight_{1, 0, 0};
    float tireVCoord_ = 0.0f;
    bool hasLastTire_ = false;
    size_t uiVboCap_ = 0, particleVboCap_ = 0, tireVboCap_ = 0;
    GLuint uiVao_ = 0, uiVbo_ = 0;
    std::vector<UiVertex> uiVerts_;
    std::vector<UiBatch> uiBatches_;
    const TrackData* track_ = nullptr;

    Vec3 sunDir_{0.52f, 0.28f, 0.81f};
    Vec3 sunColor_{1.0f, 0.82f, 0.64f};
    Vec3 ambSky_{0.35f, 0.44f, 0.55f};
    Vec3 ambGround_{0.14f, 0.13f, 0.11f};
    Vec3 fogColor_{0.62f, 0.55f, 0.46f};
};
