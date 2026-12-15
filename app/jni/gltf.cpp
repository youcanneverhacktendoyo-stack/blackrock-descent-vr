#include "gltf.h"
#include <android/log.h>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <tiny_gltf.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockGLTF", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "BlackrockGLTF", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockGLTF", __VA_ARGS__)

namespace {

Mat4 nodeMatrix(const tinygltf::Node& n) {
    Mat4 m;
    if (n.matrix.size() == 16) {
        for (int i = 0; i < 16; ++i) m.m[i] = (float)n.matrix[i];
        return m;
    }
    Vec3 t{(float)(n.translation.size() > 0 ? n.translation[0] : 0),
           (float)(n.translation.size() > 1 ? n.translation[1] : 0),
           (float)(n.translation.size() > 2 ? n.translation[2] : 0)};
    Quat r{0, 0, 0, 1};
    if (n.rotation.size() == 4) {
        r = {(float)n.rotation[0], (float)n.rotation[1], (float)n.rotation[2], (float)n.rotation[3]};
        r = quatNormalize(r);
    }
    Vec3 s{(float)(n.scale.size() > 0 ? n.scale[0] : 1),
           (float)(n.scale.size() > 1 ? n.scale[1] : 1),
           (float)(n.scale.size() > 2 ? n.scale[2] : 1)};
    return matFromTrs(t, r, s);
}

GLuint whiteTexture(bool srgb) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    unsigned char px[4] = {255, 255, 255, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, 1, 1, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    return tex;
}

GLuint uploadImage(const tinygltf::Image& img, bool srgb) {
    if (img.width <= 0 || img.height <= 0 || img.image.empty()) return whiteTexture(srgb);
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    std::vector<unsigned char> rgba((size_t)img.width * img.height * 4);
    int comp = img.component;
    const unsigned char* src = img.image.data();
    for (int y = 0; y < img.height; ++y) {
        const unsigned char* row = src + (size_t)y * img.width * comp;
        unsigned char* dst = rgba.data() + (size_t)(img.height - 1 - y) * img.width * 4;
        for (int x = 0; x < img.width; ++x) {
            dst[x * 4 + 0] = row[x * comp + 0];
            dst[x * 4 + 1] = row[x * comp + std::min(1, comp - 1)];
            dst[x * 4 + 2] = row[x * comp + std::min(2, comp - 1)];
            dst[x * 4 + 3] = comp >= 4 ? row[x * comp + 3] : 255;
        }
    }
    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, img.width, img.height,
                 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

struct AccessorReader {
    const tinygltf::Model* model = nullptr;
    const tinygltf::Accessor* acc = nullptr;
    const unsigned char* base = nullptr;
    int stride = 0;
    int comps = 0;
    int compSize = 0;
    int compType = 0;

    bool init(const tinygltf::Model& m, int index) {
        model = &m;
        if (index < 0 || index >= (int)m.accessors.size()) return false;
        acc = &m.accessors[index];
        comps = tinygltf::GetNumComponentsInType(acc->type);
        compSize = tinygltf::GetComponentSizeInBytes(acc->componentType);
        compType = acc->componentType;
        stride = comps * compSize;
        if (acc->bufferView >= 0) {
            const auto& bv = m.bufferViews[acc->bufferView];
            if (bv.byteStride > 0) stride = (int)bv.byteStride;
            base = m.buffers[bv.buffer].data.data() + bv.byteOffset + acc->byteOffset;
        }
        return true;
    }

    float get(int i, int c) const {
        const unsigned char* p = base + (size_t)i * stride + (size_t)c * compSize;
        switch (compType) {
            case TINYGLTF_COMPONENT_TYPE_FLOAT: {
                float v; memcpy(&v, p, 4); return v;
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
                return *p / 255.0f;
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
                unsigned short v; memcpy(&v, p, 2); return v / 65535.0f;
            }
            case TINYGLTF_COMPONENT_TYPE_SHORT: {
                short v; memcpy(&v, p, 2); return v / 32767.0f;
            }
            default:
                return 0.0f;
        }
    }

    int getIndex(int i) const {
        const unsigned char* p = base + (size_t)i * stride;
        switch (compType) {
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
                unsigned int v; memcpy(&v, p, 4); return (int)v;
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
                unsigned short v; memcpy(&v, p, 2); return (int)v;
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
                return (int)*p;
            default:
                return 0;
        }
    }
};

bool nameContains(const std::string& name, const char* s) {
    return name.find(s) != std::string::npos;
}

}  // namespace

bool GltfAsset::load(const Assets& assets, const char* path) {
    auto data = assets.read(path);
    if (data.empty()) {
        LOGE("Could not read %s", path);
        return false;
    }
    tinygltf::TinyGLTF loader;
    tinygltf::Model model;
    std::string err, warn;
    bool ok = loader.LoadBinaryFromMemory(&model, &err, &warn, data.data(), (unsigned int)data.size());
    if (!warn.empty()) LOGW("tinygltf warn: %s", warn.c_str());
    if (!ok) {
        LOGE("tinygltf load failed: %s", err.c_str());
        return false;
    }
    LOGI("Loaded %s: nodes=%d meshes=%d materials=%d anims=%d images=%d",
         path, (int)model.nodes.size(), (int)model.meshes.size(), (int)model.materials.size(),
         (int)model.animations.size(), (int)model.images.size());

    // textures
    std::unordered_map<int, GLuint> srgbTex, linearTex;
    auto textureFor = [&](int texIndex, bool srgb) -> GLuint {
        if (texIndex < 0 || texIndex >= (int)model.textures.size()) return 0;
        int imageIndex = model.textures[texIndex].source;
        auto& cache = srgb ? srgbTex : linearTex;
        auto it = cache.find(imageIndex);
        if (it != cache.end()) return it->second;
        GLuint tex = imageIndex >= 0 && imageIndex < (int)model.images.size()
                         ? uploadImage(model.images[imageIndex], srgb)
                         : whiteTexture(srgb);
        cache[imageIndex] = tex;
        return tex;
    };

    // materials
    materials.reserve(model.materials.size());
    for (auto& m : model.materials) {
        Material mat;
        mat.name = m.name;
        auto bc = m.pbrMetallicRoughness.baseColorFactor;
        if (bc.size() == 4) mat.baseColor = {(float)bc[0], (float)bc[1], (float)bc[2], (float)bc[3]};
        mat.roughness = (float)m.pbrMetallicRoughness.roughnessFactor;
        mat.metallic = (float)m.pbrMetallicRoughness.metallicFactor;
        if (m.pbrMetallicRoughness.baseColorTexture.index >= 0) {
            mat.tex = textureFor(m.pbrMetallicRoughness.baseColorTexture.index, true);
        }
        if (m.normalTexture.index >= 0) {
            mat.normalTex = textureFor(m.normalTexture.index, false);
        }
        mat.doubleSided = m.doubleSided;
        mat.alphaClip = (m.alphaMode == "MASK") || (m.alphaMode == "BLEND") || nameContains(mat.name, "Foliage") || nameContains(mat.name, "Needles") ||
                        nameContains(mat.name, "Leaves") || nameContains(mat.name, "Text") ||
                        nameContains(mat.name, "Logo");
        if (m.emissiveFactor.size() == 3 &&
            (m.emissiveFactor[0] > 0.01 || m.emissiveFactor[1] > 0.01 || m.emissiveFactor[2] > 0.01)) {
            mat.emissive = true;
        }
        materials.push_back(mat);
    }

    // meshes
    meshes.resize(model.meshes.size());
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
        const auto& srcMesh = model.meshes[mi];
        auto& dst = meshes[mi];
        for (const auto& prim : srcMesh.primitives) {
            if (prim.mode != TINYGLTF_MODE_TRIANGLES && prim.mode != -1) continue;
            auto pit = prim.attributes.find("POSITION");
            if (pit == prim.attributes.end()) continue;
            AccessorReader pos, nor, uv, col;
            pos.init(model, pit->second);
            int vertexCount = pos.acc->count;
            if (vertexCount <= 0) continue;
            auto nit = prim.attributes.find("NORMAL");
            if (nit != prim.attributes.end()) nor.init(model, nit->second);
            auto uit = prim.attributes.find("TEXCOORD_0");
            if (uit != prim.attributes.end()) uv.init(model, uit->second);
            auto cit = prim.attributes.find("COLOR_0");
            if (cit != prim.attributes.end()) col.init(model, cit->second);

            std::vector<float> verts((size_t)vertexCount * 12);
            Bounds bounds;
            for (int i = 0; i < vertexCount; ++i) {
                Vec3 p{pos.get(i, 0), pos.get(i, 1), pos.get(i, 2)};
                bounds.add(p);
                Vec3 n{0, 1, 0};
                if (nor.base) n = {nor.get(i, 0), nor.get(i, 1), nor.get(i, 2)};
                Vec2 t{0, 0};
                if (uv.base) t = {uv.get(i, 0), uv.get(i, 1)};
                Vec4 c{1, 1, 1, 1};
                if (col.base) {
                    c = {col.get(i, 0), col.get(i, 1), col.get(i, 2),
                         col.acc->type == TINYGLTF_TYPE_VEC4 ? col.get(i, 3) : 1.0f};
                }
                float* v = verts.data() + (size_t)i * 12;
                v[0] = p.x; v[1] = p.y; v[2] = p.z;
                v[3] = n.x; v[4] = n.y; v[5] = n.z;
                v[6] = t.x; v[7] = t.y;
                v[8] = c.x; v[9] = c.y; v[10] = c.z; v[11] = c.w;
            }
            std::vector<uint32_t> indices;
            if (prim.indices >= 0) {
                AccessorReader idx;
                idx.init(model, prim.indices);
                indices.resize(idx.acc->count);
                for (int i = 0; i < idx.acc->count; ++i) indices[i] = (uint32_t)idx.getIndex(i);
            } else {
                indices.resize(vertexCount);
                for (int i = 0; i < vertexCount; ++i) indices[i] = (uint32_t)i;
            }
            MeshPart part;
            part.indexCount = (GLuint)indices.size();
            part.material = prim.material;
            glGenVertexArrays(1, &part.vao);
            glGenBuffers(1, &part.vbo);
            glGenBuffers(1, &part.ibo);
            glBindVertexArray(part.vao);
            glBindBuffer(GL_ARRAY_BUFFER, part.vbo);
            glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, part.ibo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(uint32_t),
                         indices.data(), GL_STATIC_DRAW);
            const int stride = 12 * sizeof(float);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
            glBindVertexArray(0);
            dst.parts.push_back(part);
            dst.bounds.addBounds(bounds);
        }
    }

    // nodes
    nodes.resize(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& n = model.nodes[i];
        Node& d = nodes[i];
        d.name = n.name;
        d.mesh = n.mesh;
        d.baseLocal = nodeMatrix(n);
        if (!n.matrix.empty()) d.hasMatrix = true;
        if (n.translation.size() == 3) d.t = {(float)n.translation[0], (float)n.translation[1], (float)n.translation[2]};
        if (n.rotation.size() == 4) d.r = quatNormalize({(float)n.rotation[0], (float)n.rotation[1],
                                                         (float)n.rotation[2], (float)n.rotation[3]});
        if (n.scale.size() == 3) d.s = {(float)n.scale[0], (float)n.scale[1], (float)n.scale[2]};
        d.baseT = d.t;
        d.baseR = d.r;
        d.baseS = d.s;
        d.children = n.children;
    }
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        for (int c : model.nodes[i].children) {
            if (c >= 0 && c < (int)nodes.size()) nodes[c].parent = (int)i;
        }
    }
    if (!model.scenes.empty()) {
        int si = model.defaultScene >= 0 ? model.defaultScene : 0;
        roots = model.scenes[si].nodes;
    } else {
        for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].parent < 0) roots.push_back((int)i);
    }

    // animations
    for (const auto& a : model.animations) {
        Animation anim;
        anim.name = a.name.empty() ? "anim" : a.name;
        for (const auto& ch : a.channels) {
            if (ch.target_node < 0 || ch.target_node >= (int)nodes.size()) continue;
            AnimChannel c;
            c.node = ch.target_node;
            if (ch.target_path == "translation") c.path = 0;
            else if (ch.target_path == "rotation") c.path = 1;
            else if (ch.target_path == "scale") c.path = 2;
            else continue;
            if (ch.sampler < 0 || ch.sampler >= (int)a.samplers.size()) continue;
            const auto& sm = a.samplers[ch.sampler];
            AccessorReader in, out;
            if (!in.init(model, sm.input) || !out.init(model, sm.output)) continue;
            c.interp = sm.interpolation == "STEP" ? 1 : 0;
            c.times.resize(in.acc->count);
            for (int k = 0; k < in.acc->count; ++k) c.times[k] = in.get(k, 0);
            int comps = out.comps;
            c.values.resize((size_t)in.acc->count * comps);
            for (int k = 0; k < in.acc->count; ++k)
                for (int j = 0; j < comps; ++j)
                    c.values[(size_t)k * comps + j] = out.get(k, j);
            if (!c.times.empty()) anim.duration = std::max(anim.duration, c.times.back());
            nodes[c.node].animated = true;
            anim.channels.push_back(std::move(c));
        }
        if (!anim.channels.empty()) animations.push_back(std::move(anim));
    }

    // dynamic subtrees (animated node and all descendants cannot be static-instanced)
    for (auto& a : animations) {
        for (auto& c : a.channels) {
            std::vector<int> stack{c.node};
            while (!stack.empty()) {
                int n = stack.back(); stack.pop_back();
                if (n < 0 || n >= (int)nodes.size()) continue;
                nodes[n].dynamic = true;
                for (int ch : nodes[n].children) stack.push_back(ch);
            }
        }
    }
    int dynamicCount = 0;
    for (auto& n : nodes) if (n.dynamic) ++dynamicCount;
    LOGI("Dynamic nodes: %d, roots: %d", dynamicCount, (int)roots.size());
    return true;
}

int GltfAsset::findAnimation(const char* substr) const {
    for (size_t i = 0; i < animations.size(); ++i) {
        if (animations[i].name.find(substr) != std::string::npos) return (int)i;
    }
    return -1;
}

void GltfAsset::computeWorld(int node, const std::vector<Mat4>& local, std::vector<Mat4>& world) const {
    if (node < 0 || node >= (int)nodes.size()) return;
    if (nodes[node].parent >= 0) world[node] = world[nodes[node].parent] * local[node];
    else world[node] = local[node];
    for (int c : nodes[node].children) computeWorld(c, local, world);
}

void GltfAsset::shutdown() {
    for (auto& m : meshes) {
        for (auto& p : m.parts) {
            glDeleteBuffers(1, &p.vbo);
            glDeleteBuffers(1, &p.ibo);
            glDeleteVertexArrays(1, &p.vao);
        }
    }
    for (auto& m : materials) {
        if (m.tex) glDeleteTextures(1, &m.tex);
        if (m.normalTex) glDeleteTextures(1, &m.normalTex);
    }
    meshes.clear();
    materials.clear();
    nodes.clear();
    animations.clear();
}
