#pragma once
#include <GLES3/gl3.h>
#include "gmath.h"
#include "assets.h"
#include <string>
#include <vector>
#include <unordered_map>

struct Bounds {
    Vec3 mn{1e9f, 1e9f, 1e9f};
    Vec3 mx{-1e9f, -1e9f, -1e9f};
    bool valid = false;
    void add(const Vec3& p) {
        mn.x = std::min(mn.x, p.x); mn.y = std::min(mn.y, p.y); mn.z = std::min(mn.z, p.z);
        mx.x = std::max(mx.x, p.x); mx.y = std::max(mx.y, p.y); mx.z = std::max(mx.z, p.z);
        valid = true;
    }
    void addBounds(const Bounds& b) {
        if (!b.valid) return;
        add(b.mn); add(b.mx);
    }
    Vec3 center() const { return (mn + mx) * 0.5f; }
    float radius() const { return valid ? length(mx - mn) * 0.5f : 1e9f; }
};

struct Material {
    std::string name;
    GLuint tex = 0;
    GLuint normalTex = 0;
    Vec4 baseColor{1, 1, 1, 1};
    float roughness = 1.0f;
    float metallic = 0.0f;
    bool alphaClip = false;
    bool doubleSided = false;
    bool emissive = false;
};

struct MeshPart {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ibo = 0;
    GLuint indexCount = 0;
    int material = -1;
};

struct GpuMesh {
    std::vector<MeshPart> parts;
    Bounds bounds;
};

struct Node {
    std::string name;
    int mesh = -1;
    int parent = -1;
    std::vector<int> children;
    Mat4 baseLocal;
    Vec3 t{0, 0, 0};
    Quat r;
    Vec3 s{1, 1, 1};
    Vec3 baseT{0, 0, 0};
    Quat baseR;
    Vec3 baseS{1, 1, 1};
    bool hasMatrix = false;
    bool animated = false;
    bool dynamic = false;
};

struct AnimChannel {
    int node = -1;
    int path = 0;  // 0 translation, 1 rotation, 2 scale
    std::vector<float> times;
    std::vector<float> values;  // 3 or 4 floats per key
    int interp = 0;  // 0 linear, 1 step
};

struct Animation {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimChannel> channels;
};

class GltfAsset {
public:
    bool load(const Assets& assets, const char* path);
    void shutdown();

    std::vector<Node> nodes;
    std::vector<GpuMesh> meshes;
    std::vector<Material> materials;
    std::vector<Animation> animations;
    std::vector<int> roots;

    int findAnimation(const char* substr) const;
    void computeWorld(int node, const std::vector<Mat4>& local, std::vector<Mat4>& world) const;
};
