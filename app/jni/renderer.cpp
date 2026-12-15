#include "renderer.h"
#include <android/log.h>
#include <stb_image.h>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <unordered_map>
#include <functional>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BlackrockRender", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "BlackrockRender", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockRender", __VA_ARGS__)

namespace {

GLuint compileShader(GLenum type, const char* src, const char* label) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOGE("Shader %s compile failed: %s", label, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc, const char* label) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc, label);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc, label);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("Program %s link failed: %s", label, log);
        glDeleteProgram(p);
        p = 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

GLint loc(GLuint program, const char* name) {
    static std::unordered_map<uint64_t, GLint> cache;
    uint32_t h = 2166136261u;
    for (const char* p = name; *p; ++p) {
        h ^= (uint8_t)*p;
        h *= 16777619u;
    }
    uint64_t key = ((uint64_t)program << 32) | h;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    GLint l = glGetUniformLocation(program, name);
    cache.emplace(key, l);
    return l;
}

struct FrustumPlanes {
    Vec4 p[6];
    static FrustumPlanes fromViewProj(const Mat4& vp) {
        FrustumPlanes f;
        auto row = [&](int r) -> Vec4 {
            return {vp.at(r, 0), vp.at(r, 1), vp.at(r, 2), vp.at(r, 3)};
        };
        Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
        auto add = [](Vec4 a, Vec4 b) -> Vec4 { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; };
        auto sub = [](Vec4 a, Vec4 b) -> Vec4 { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; };
        f.p[0] = add(r3, r0);
        f.p[1] = sub(r3, r0);
        f.p[2] = add(r3, r1);
        f.p[3] = sub(r3, r1);
        f.p[4] = add(r3, r2);
        f.p[5] = sub(r3, r2);
        return f;
    }
    bool visible(const Bounds& b) const {
        if (!b.valid) return true;
        for (int i = 0; i < 6; ++i) {
            const Vec4& pl = p[i];
            float px = pl.x >= 0.0f ? b.mx.x : b.mn.x;
            float py = pl.y >= 0.0f ? b.mx.y : b.mn.y;
            float pz = pl.z >= 0.0f ? b.mx.z : b.mn.z;
            if (pl.x * px + pl.y * py + pl.z * pz + pl.w < 0.0f) return false;
        }
        return true;
    }
};

const char* kLitVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec4 aColor;
uniform mat4 uViewProj;
uniform mat4 uModel;
uniform mat4 uLightVP;
out vec3 vWorld;
out vec3 vNormal;
out vec2 vUV;
out vec4 vColor;
out vec4 vLightPos;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorld = wp.xyz;
    vNormal = mat3(uModel) * aNormal;
    vUV = aUV;
    vColor = aColor;
    vLightPos = uLightVP * wp;
    gl_Position = uViewProj * wp;
}
)";

const char* kLitInstVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec4 aColor;
layout(location=4) in vec4 aM0;
layout(location=5) in vec4 aM1;
layout(location=6) in vec4 aM2;
layout(location=7) in vec4 aM3;
uniform mat4 uViewProj;
uniform mat4 uLightVP;
out vec3 vWorld;
out vec3 vNormal;
out vec2 vUV;
out vec4 vColor;
out vec4 vLightPos;
void main() {
    mat4 model = mat4(aM0, aM1, aM2, aM3);
    vec4 wp = model * vec4(aPos, 1.0);
    vWorld = wp.xyz;
    vNormal = mat3(model) * aNormal;
    vUV = aUV;
    vColor = aColor;
    vLightPos = uLightVP * wp;
    gl_Position = uViewProj * wp;
}
)";

const char* kLitFS = R"(#version 300 es
precision highp float;
in vec3 vWorld;
in vec3 vNormal;
in vec2 vUV;
in vec4 vColor;
in vec4 vLightPos;
uniform sampler2D uTex;
uniform sampler2D uNormalTex;
uniform vec4 uBaseColor;
uniform float uRoughness;
uniform float uMetallic;
uniform float uAlphaClip;
uniform float uHasNormal;
uniform float uEmissive;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uAmbSky;
uniform vec3 uAmbGround;
uniform vec3 uFogColor;
uniform vec3 uCamPos;
uniform float uFogDensity;
uniform sampler2D uShadowMap;
uniform mat4 uLightVP;
uniform float uShadowEnabled;
uniform float uShadowDebug;
uniform float uDetail;
uniform vec3 uHeadlightPos;
uniform vec3 uHeadlightDir;
uniform float uHeadlightOn;
out vec4 fragColor;

float shadowFactor(float ndl) {
    if (ndl <= 0.001) return 0.0;
    vec3 sc = (vLightPos.xyz / vLightPos.w) * 0.5 + 0.5;
    if (sc.x < 0.0 || sc.x > 1.0 || sc.y < 0.0 || sc.y > 1.0 || sc.z > 1.0) return 1.0;
    float bias = max(0.0032 * (1.0 - ndl), 0.0009);
    const float t = 1.0 / 2048.0;
    float z = sc.z - bias;
    float sum = 0.0;
    sum += (z > texture(uShadowMap, sc.xy + vec2(-t, -t)).r) ? 0.0 : 1.0;
    sum += (z > texture(uShadowMap, sc.xy + vec2( t, -t)).r) ? 0.0 : 1.0;
    sum += (z > texture(uShadowMap, sc.xy + vec2(-t,  t)).r) ? 0.0 : 1.0;
    sum += (z > texture(uShadowMap, sc.xy + vec2( t,  t)).r) ? 0.0 : 1.0;
    float raw = sum * 0.25;
    vec2 edge = min(sc.xy, 1.0 - sc.xy);
    float fade = smoothstep(0.0, 0.09, min(edge.x, edge.y));
    return mix(1.0, raw, fade);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec4 tex = texture(uTex, vUV);
    vec4 albedo = tex * vColor * uBaseColor;
    if (uDetail > 0.01) {
        vec3 d1 = texture(uTex, vUV * 0.31 + vec2(0.13, 0.71)).rgb;
        vec3 d2 = texture(uTex, vUV * 3.7 + vec2(0.31, 0.17)).rgb;
        albedo.rgb *= mix(vec3(1.0), d1 * 1.15 + 0.42, uDetail);
        albedo.rgb *= mix(vec3(1.0), d2 * 1.05 + 0.48, uDetail * 0.5);
    }
    if (uAlphaClip > 0.5 && albedo.a < 0.36) discard;
    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) n = -n;
    if (uHasNormal > 0.5) {
        vec3 dp1 = dFdx(vWorld);
        vec3 dp2 = dFdy(vWorld);
        vec2 duv1 = dFdx(vUV);
        vec2 duv2 = dFdy(vUV);
        vec3 Traw = dp1 * duv2.y - dp2 * duv1.y;
        vec3 Braw = -dp1 * duv2.x + dp2 * duv1.x;
        if (dot(Traw, Traw) > 1e-8 && dot(Braw, Braw) > 1e-8) {
            vec3 T = normalize(Traw);
            vec3 B = normalize(Braw);
            mat3 TBN = mat3(T, B, n);
            vec3 nm = texture(uNormalTex, vUV).xyz * 2.0 - 1.0;
            n = normalize(TBN * nm);
        }
    }
    float ndl = max(dot(n, uSunDir), 0.0);
    float sh = (uShadowEnabled > 0.5) ? shadowFactor(ndl) : 1.0;
    // World-space dappled pine canopy shadows: creates thrilling sunlit strobe & forest realism at speed!
    vec2 sp = vWorld.xz * 0.145 + vec2(vWorld.y * 0.04, -vWorld.y * 0.03);
    float dap = sin(sp.x * 1.7 + sin(sp.y * 1.3)) * cos(sp.y * 1.9 - cos(sp.x * 1.1));
    float dap2 = sin(sp.x * 3.9 - sp.y * 2.7) * 0.5 + 0.5;
    float canopy = smoothstep(-0.35, 0.65, dap * 0.65 + (dap2 - 0.5) * 0.7);
    sh *= mix(0.46, 1.0, canopy);
    if (uShadowDebug > 0.5) { fragColor = vec4(vec3(sh), 1.0); return; }

    vec3 viewDir = normalize(uCamPos - vWorld);
    float ndv = max(dot(n, viewDir), 0.001);
    float rough = clamp(uRoughness, 0.06, 1.0);
    // Procedural multi-scale micro-gravel & tactile alpine dirt grain (crisp right under the front tire!)
    if (uDetail > 0.45) {
        float grit1 = sin(vWorld.x * 19.3 + sin(vWorld.z * 17.1)) * cos(vWorld.z * 21.7 - cos(vWorld.x * 13.9));
        float grit2 = sin(vWorld.x * 47.0 - vWorld.z * 53.0) * cos(vWorld.x * 39.0 + vWorld.z * 43.0);
        float micro = grit1 * 0.6 + grit2 * 0.4;
        albedo.rgb *= (0.91 + 0.16 * micro);
        rough = clamp(max(rough, 0.78) - micro * 0.10, 0.66, 0.96);
    }
    float metal = clamp(uMetallic, 0.0, 1.0);

    // GGX microfacet specular + Schlick Fresnel
    vec3 h = normalize(uSunDir + viewDir);
    float ndh = max(dot(n, h), 0.0);
    float vdh = max(dot(viewDir, h), 0.0);
    vec3 F0 = mix(vec3(0.04), albedo.rgb, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
    float a2 = rough * rough * rough * rough;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * denom * denom + 0.0001);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float G = (ndv / (ndv * (1.0 - k) + k)) * (ndl / (ndl * (1.0 - k) + k));
    vec3 spec = (D * G * F) / (4.0 * ndv * ndl + 0.001);

    vec3 kD = (1.0 - F) * (1.0 - metal);
    vec3 amb = mix(uAmbGround, uAmbSky, n.y * 0.5 + 0.5);
    vec3 col = albedo.rgb * kD * amb + (albedo.rgb * kD + spec * 1.15) * uSunColor * ndl * sh;

    // Warm bounce fill + Fresnel sky rim for crisp silhouette readability
    float fill = max(dot(n, -uSunDir), 0.0);
    col += albedo.rgb * vec3(0.55, 0.48, 0.40) * fill * 0.36;
    if (uHeadlightOn > 0.5) {
        vec3 toFrag = vWorld - uHeadlightPos;
        float dist = length(toFrag);
        vec3 ld = toFrag / max(dist, 0.001);
        float spot = smoothstep(0.68, 0.94, dot(ld, normalize(uHeadlightDir)));
        float atten = 1.0 / (1.0 + 0.035 * dist + 0.0045 * dist * dist);
        float hndl = max(dot(n, -ld), 0.0);
        col += albedo.rgb * vec3(1.10, 1.06, 0.92) * (spot * atten * (0.35 + 1.65 * hndl)) * 2.2;
    }
    float gloss = 1.0 - rough;
    float fresnelRim = pow(1.0 - ndv, 4.0) * (gloss * gloss);
    col += mix(uAmbSky, uSunColor * 0.55, metal) * fresnelRim * (0.18 + 0.65 * metal);
    col += albedo.rgb * uEmissive;

    // Aerial perspective fog with subtle golden-hour sun in-scattering
    float dist = length(uCamPos - vWorld);
    float fog = 1.0 - exp(-uFogDensity * dist);
    float sunAmt = pow(max(dot(-viewDir, uSunDir), 0.0), 10.0);
    vec3 fogCol = mix(uFogColor, vec3(0.95, 0.66, 0.36), sunAmt * 0.24);
    col = mix(col, fogCol, clamp(fog, 0.0, 1.0));

    col = aces(col * 1.02);
    col = pow(col, vec3(1.0 / 2.2));
    fragColor = vec4(col, 1.0);
}
)";

const char* kDepthVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
uniform mat4 uLightVP;
uniform mat4 uModel;
void main() { gl_Position = uLightVP * uModel * vec4(aPos, 1.0); }
)";
const char* kDepthInstVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=4) in vec4 aM0;
layout(location=5) in vec4 aM1;
layout(location=6) in vec4 aM2;
layout(location=7) in vec4 aM3;
uniform mat4 uLightVP;
void main() {
    mat4 model = mat4(aM0, aM1, aM2, aM3);
    gl_Position = uLightVP * model * vec4(aPos, 1.0);
}
)";
const char* kDepthFS = R"(#version 300 es
precision mediump float;
void main() {}
)";

const char* kSkyVS = R"(#version 300 es
layout(location=0) in vec2 aPos;
out vec2 vNdc;
void main() {
    vNdc = aPos;
    gl_Position = vec4(aPos, 0.999, 1.0);
}
)";

const char* kSkyFS = R"(#version 300 es
precision highp float;
in vec2 vNdc;
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform sampler2D uSky;
uniform vec3 uFogColor;
uniform int uSkyMode;
uniform float uTime;
out vec4 fragColor;

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    vec4 clip = vec4(vNdc, 1.0, 1.0);
    vec4 wp = uInvViewProj * clip;
    vec3 dir = normalize(wp.xyz / wp.w - uCamPos);
    float u = 0.5 + atan(dir.x, -dir.z) / (2.0 * 3.14159265);
    float v = 0.5 + asin(clamp(dir.y, -1.0, 1.0)) / 3.14159265;
    vec3 col = texture(uSky, vec2(u, v)).rgb;

    if (uSkyMode == 1) {
        // Emerald morning mist
        col = mix(col, col * vec3(0.86, 1.04, 1.02), 0.45);
    } else if (uSkyMode == 2) {
        // Sunset copper canyon
        float hz = 1.0 - smoothstep(0.0, 0.38, abs(dir.y));
        col = col * vec3(1.08, 0.88, 0.74) + vec3(0.24, 0.09, 0.03) * hz;
    } else if (uSkyMode == 3) {
        // Misty silver-blue creek
        col = mix(col, col * vec3(0.82, 0.94, 1.10), 0.50);
    } else if (uSkyMode == 4) {
        // Aurora Borealis starry twilight (preserves distant mountain silhouettes!)
        float lum = dot(col, vec3(0.299, 0.587, 0.114));
        col = mix(vec3(0.025, 0.045, 0.10), col * vec3(0.18, 0.28, 0.52), 0.42);
        if (dir.y > 0.03) {
            vec2 starUv = vec2(u * 260.0, dir.y * 140.0);
            vec2 gid = floor(starUv);
            float h = hash21(gid);
            if (h > 0.986) {
                vec2 gv = fract(starUv) - 0.5;
                float d = length(gv);
                float tw = 0.65 + 0.35 * sin(uTime * 3.0 + h * 60.0);
                col += vec3(0.85, 0.92, 1.0) * smoothstep(0.22, 0.02, d) * tw * smoothstep(0.03, 0.25, dir.y);
            }
            // Shimmering aurora curtains
            float wave1 = sin(u * 18.0 + uTime * 0.28 + sin(u * 7.0 - uTime * 0.15)) * 0.5 + 0.5;
            float band = smoothstep(0.06, 0.22, dir.y) * (1.0 - smoothstep(0.28, 0.62, dir.y));
            float curtain = pow(wave1, 2.2) * band * smoothstep(0.12, 0.48, lum + 0.18);
            vec3 aurCol = mix(vec3(0.10, 0.92, 0.52), vec3(0.25, 0.55, 1.0), sin(u * 9.0 + uTime * 0.2) * 0.5 + 0.5);
            col += aurCol * curtain * 0.85;
        }
    }

    float below = 1.0 - smoothstep(-0.32, 0.03, dir.y);
    col = mix(col, uFogColor * 0.45, below);
    col = aces(col * (uSkyMode == 4 ? 0.95 : 0.76));
    col = pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2));
    fragColor = vec4(col, 1.0);
}
)";

const char* kUiVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aColor;
uniform mat4 uViewProj;
out vec2 vUV;
out vec4 vColor;
void main() {
    vUV = aUV;
    vColor = aColor;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

const char* kUiFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec4 vColor;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    vec4 c = texture(uTex, vUV) * vColor;
    if (c.a < 0.004) discard;
    fragColor = c;
}
)";

const char* kParticleVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aColor;
uniform mat4 uViewProj;
out vec2 vUV;
out vec4 vColor;
void main() {
    vUV = aUV;
    vColor = aColor;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";
const char* kParticleFS = R"(#version 300 es
precision mediump float;
in vec2 vUV;
in vec4 vColor;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    vec4 c = texture(uTex, vUV) * vColor;
    if (c.a < 0.008) discard;
    fragColor = c;
}
)";

const char* kOverlayVS = R"(#version 300 es
layout(location=0) in vec2 aPos;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* kDebugVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
void main() { gl_Position = uViewProj * uModel * vec4(aPos, 1.0); }
)";
const char* kDebugFS = R"(#version 300 es
precision highp float;
out vec4 fragColor;
void main() { fragColor = vec4(1.0, 0.0, 1.0, 1.0); }
)";

const char* kOverlayFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
uniform sampler2D uTex;
uniform float uAlpha;
out vec4 fragColor;
void main() {
    vec4 c = texture(uTex, vUV);
    fragColor = vec4(c.rgb, c.a * uAlpha);
}
)";

GLuint loadPng(const Assets& assets, const char* path, bool srgb, bool clampS, bool clampT) {
    auto data = assets.read(path);
    if (data.empty()) return 0;
    int w = 0, h = 0, comp = 0;
    unsigned char* pixels = stbi_load_from_memory(data.data(), (int)data.size(), &w, &h, &comp, 4);
    if (!pixels) {
        LOGE("stbi failed: %s", path);
        return 0;
    }
    std::vector<unsigned char> flipped((size_t)w * h * 4);
    for (int y = 0; y < h; ++y) {
        memcpy(flipped.data() + (size_t)(h - 1 - y) * w * 4, pixels + (size_t)y * w * 4, (size_t)w * 4);
    }
    stbi_image_free(pixels);
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampS ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampT ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    static float maxAniso = -1.0f;
    if (maxAniso < 0.0f) {
        const char* exts = (const char*)glGetString(GL_EXTENSIONS);
        if (exts && strstr(exts, "GL_EXT_texture_filter_anisotropic")) {
            glGetFloatv(0x84FF, &maxAniso); // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
            maxAniso = std::min(maxAniso, 8.0f);
        } else {
            maxAniso = 0.0f;
        }
    }
    if (maxAniso >= 2.0f) {
        glTexParameterf(GL_TEXTURE_2D, 0x84FE, maxAniso); // GL_TEXTURE_MAX_ANISOTROPY_EXT
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    LOGI("Texture %s %dx%d", path, w, h);
    return tex;
}

GLuint makeWhiteTexture() {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    unsigned char px[4] = {255, 255, 255, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

void sampleChannel(const AnimChannel& ch, float t, Vec3& trans, Quat& rot, Vec3& scale, bool& hasT, bool& hasR, bool& hasS) {
    if (ch.times.empty()) return;
    t = clampf(t, ch.times.front(), ch.times.back());
    int idx = 0;
    while (idx + 1 < (int)ch.times.size() && ch.times[idx + 1] < t) ++idx;
    int comps = ch.path == 1 ? 4 : 3;
    auto valueAt = [&](int k, int c) -> float {
        if (ch.values.size() < (size_t)(k + 1) * comps) return 0;
        return ch.values[(size_t)k * comps + c];
    };
    if (ch.interp == 1) {
        if (ch.path == 0) { trans = {valueAt(idx, 0), valueAt(idx, 1), valueAt(idx, 2)}; hasT = true; }
        else if (ch.path == 1) { rot = {valueAt(idx, 0), valueAt(idx, 1), valueAt(idx, 2), valueAt(idx, 3)}; hasR = true; }
        else if (ch.path == 2) { scale = {valueAt(idx, 0), valueAt(idx, 1), valueAt(idx, 2)}; hasS = true; }
        return;
    }
    int n = idx + 1 < (int)ch.times.size() ? idx + 1 : idx;
    float t0 = ch.times[idx];
    float t1 = ch.times[n];
    float a = (t1 > t0) ? clampf((t - t0) / (t1 - t0), 0, 1) : 0;
    if (ch.path == 0) {
        trans = {lerpf(valueAt(idx, 0), valueAt(n, 0), a),
                 lerpf(valueAt(idx, 1), valueAt(n, 1), a),
                 lerpf(valueAt(idx, 2), valueAt(n, 2), a)};
        hasT = true;
    } else if (ch.path == 1) {
        Quat q0{valueAt(idx, 0), valueAt(idx, 1), valueAt(idx, 2), valueAt(idx, 3)};
        Quat q1{valueAt(n, 0), valueAt(n, 1), valueAt(n, 2), valueAt(n, 3)};
        rot = quatSlerp(quatNormalize(q0), quatNormalize(q1), a);
        hasR = true;
    } else if (ch.path == 2) {
        scale = {lerpf(valueAt(idx, 0), valueAt(n, 0), a),
                 lerpf(valueAt(idx, 1), valueAt(n, 1), a),
                 lerpf(valueAt(idx, 2), valueAt(n, 2), a)};
        hasS = true;
    }
}

void applyChannelToNode(GltfAsset& asset, const AnimChannel& ch, float t) {
    if (ch.node < 0 || ch.node >= (int)asset.nodes.size()) return;
    auto& node = asset.nodes[ch.node];
    Vec3 tr = node.t;
    Quat rot = node.r;
    Vec3 sc = node.s;
    bool hasT = false, hasR = false, hasS = false;
    sampleChannel(ch, t, tr, rot, sc, hasT, hasR, hasS);
    if (hasT) node.t = tr;
    if (hasR) node.r = rot;
    if (hasS) node.s = sc;
}

Mat4 composeNode(const Node& n, bool animated) {
    if (!animated) return n.baseLocal;
    return matFromTrs(n.t, n.r, n.s);
}

}  // namespace

bool Renderer::compilePrograms() {
    progLit_ = linkProgram(kLitVS, kLitFS, "lit");
    progLitInst_ = linkProgram(kLitInstVS, kLitFS, "litInst");
    progSky_ = linkProgram(kSkyVS, kSkyFS, "sky");
    progUi_ = linkProgram(kUiVS, kUiFS, "ui");
    progOverlay_ = linkProgram(kOverlayVS, kOverlayFS, "overlay");
    progDebug_ = linkProgram(kDebugVS, kDebugFS, "debug");
    progDepth_ = linkProgram(kDepthVS, kDepthFS, "depth");
    progDepthInst_ = linkProgram(kDepthInstVS, kDepthFS, "depthInst");
    progParticle_ = linkProgram(kParticleVS, kParticleFS, "particle");
    return progLit_ && progLitInst_ && progSky_ && progUi_ && progOverlay_ && progDebug_ &&
           progDepth_ && progDepthInst_ && progParticle_;
}

bool Renderer::init(const Assets& assets, const TrackData& track) {
    if (!compilePrograms()) return false;
    loadTextures(assets);
    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadowSize_, shadowSize_, 0,
                 GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    GLenum fs = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (fs != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("Shadow FBO incomplete 0x%x", fs);
        glDeleteFramebuffers(1, &shadowFbo_);
        glDeleteTextures(1, &shadowTex_);
        shadowFbo_ = shadowTex_ = 0;
    } else {
        LOGI("Shadow map %d ready", shadowSize_);
    }
    if (!world_.load(assets, "models/world.glb")) return false;
    if (!bike_.load(assets, "models/bike.glb")) return false;
    track_ = &track;
    wLocal_.resize(world_.nodes.size());
    wWorld_.resize(world_.nodes.size());
    for (size_t i = 0; i < world_.nodes.size(); ++i) wLocal_[i] = world_.nodes[i].baseLocal;
    for (int r : world_.roots) world_.computeWorld(r, wLocal_, wWorld_);
    bLocal_.resize(bike_.nodes.size());
    bWorld_.resize(bike_.nodes.size());
    for (size_t i = 0; i < bike_.nodes.size(); ++i) bLocal_[i] = bike_.nodes[i].baseLocal;
    for (int r : bike_.roots) bike_.computeWorld(r, bLocal_, bWorld_);
    buildWorldInstances(track);

    animatedWorldNodes_.clear();
    dynamicWorldRoots_.clear();
    dynamicMeshNodes_.clear();
    for (size_t i = 0; i < world_.nodes.size(); ++i) {
        if (world_.nodes[i].animated) animatedWorldNodes_.push_back((int)i);
        if (world_.nodes[i].dynamic && world_.nodes[i].mesh >= 0 &&
            world_.nodes[i].mesh < (int)world_.meshes.size()) {
            dynamicMeshNodes_.push_back((int)i);
        }
    }
    std::function<bool(int)> hasDynamic = [&](int idx) -> bool {
        const auto& nd = world_.nodes[idx];
        if (nd.animated || nd.dynamic) return true;
        for (int c : nd.children) {
            if (hasDynamic(c)) return true;
        }
        return false;
    };
    for (int r : world_.roots) {
        if (hasDynamic(r)) dynamicWorldRoots_.push_back(r);
    }

    worldMatCache_.resize(world_.materials.size());
    for (size_t i = 0; i < world_.materials.size(); ++i) {
        const auto& nm = world_.materials[i].name;
        auto& mc = worldMatCache_[i];
        if (nm.find("Trail") != std::string::npos) { mc.bright = 1.18f; mc.detail = 0.85f; }
        else if (nm.find("Terrain") != std::string::npos) { mc.bright = 0.95f; mc.detail = 0.60f; }
        else if (nm.find("Wood") != std::string::npos || nm.find("TapePost") != std::string::npos) {
            mc.bright = 1.35f;
            mc.detail = (nm.find("Wood") != std::string::npos) ? 0.25f : 0.0f;
        } else if (nm.find("Rock") != std::string::npos) {
            mc.detail = 0.25f;
        }
        mc.castsShadow = (nm.find("Terrain") == std::string::npos &&
                          nm.find("Trail") == std::string::npos &&
                          nm.find("Foliage") == std::string::npos &&
                          nm.find("Text") == std::string::npos &&
                          nm.find("Banner") == std::string::npos);
    }
    bikeMatCache_.resize(bike_.materials.size());
    for (size_t i = 0; i < bike_.materials.size(); ++i) {
        const auto& m = bike_.materials[i];
        bikeMatCache_[i].bright = 1.0f;
        bikeMatCache_[i].detail = 0.0f;
        bikeMatCache_[i].castsShadow = (!m.alphaClip && m.name.find("Logo") == std::string::npos);
    }

    bikeAnimSteer_ = bike_.findAnimation("Steer");
    bikeAnimFork_ = bike_.findAnimation("ForkCompress");
    bikeAnimWheel_ = bike_.findAnimation("WheelSpin");
    bikeAnimBrakeR_ = bike_.findAnimation("BrakeR");
    bikeAnimBrakeL_ = bike_.findAnimation("BrakeL");
    bikeAnimIdle_ = bike_.findAnimation("RiderIdle");
    particleVerts_.reserve(2048);

    LOGI("Precomputed caches: animNodes=%zu dynRoots=%zu dynMeshes=%zu",
         animatedWorldNodes_.size(), dynamicWorldRoots_.size(), dynamicMeshNodes_.size());
    sunDir_ = normalize(Vec3{0.52f, 0.37f, -0.77f});
    LOGI("Renderer ready");
    return true;
}

void Renderer::loadTextures(const Assets& assets) {
    skyTex_ = loadPng(assets, "textures/sky.png", true, false, true);
    fontTex_ = loadPng(assets, "textures/font_atlas.png", false, true, true);
    if (fontTex_) {
        glBindTexture(GL_TEXTURE_2D, fontTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    logoTex_ = loadPng(assets, "textures/logo.png", false, true, true);
    helpTex_ = loadPng(assets, "textures/help_zh.png", false, true, true);
    panelTex_ = loadPng(assets, "textures/ui_panel.png", false, true, true);
    gloveTex_ = loadPng(assets, "textures/glove.png", true, true, true);
    {
        struct GV { float px, py, pz, nx, ny, nz, u, v, r, g, b, a; };
        auto addFace = [](std::vector<GV>& vs, std::vector<uint32_t>& is,
                          Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n) {
            uint32_t base = (uint32_t)vs.size();
            vs.push_back({p0.x, p0.y, p0.z, n.x, n.y, n.z, 0, 0, 1, 1, 1, 1});
            vs.push_back({p1.x, p1.y, p1.z, n.x, n.y, n.z, 1, 0, 1, 1, 1, 1});
            vs.push_back({p2.x, p2.y, p2.z, n.x, n.y, n.z, 1, 1, 1, 1, 1, 1});
            vs.push_back({p3.x, p3.y, p3.z, n.x, n.y, n.z, 0, 1, 1, 1, 1, 1});
            is.insert(is.end(), {base, base+1, base+2, base, base+2, base+3});
        };
        std::vector<GV> vs;
        std::vector<uint32_t> is;
        float x = 0.048f, y = 0.022f, z = 0.085f;
        addFace(vs, is, {-x, y, z}, { x, y, z}, { x, y,-z}, {-x, y,-z}, { 0, 1, 0});
        addFace(vs, is, {-x,-y,-z}, { x,-y,-z}, { x,-y, z}, {-x,-y, z}, { 0,-1, 0});
        addFace(vs, is, {-x,-y, z}, { x,-y, z}, { x, y, z}, {-x, y, z}, { 0, 0, 1});
        addFace(vs, is, { x,-y,-z}, {-x,-y,-z}, {-x, y,-z}, { x, y,-z}, { 0, 0,-1});
        addFace(vs, is, { x,-y, z}, { x,-y,-z}, { x, y,-z}, { x, y, z}, { 1, 0, 0});
        addFace(vs, is, {-x,-y,-z}, {-x,-y, z}, {-x, y, z}, {-x, y,-z}, {-1, 0, 0});
        glGenVertexArrays(1, &gloveVao_);
        glGenBuffers(1, &gloveVbo_);
        glGenBuffers(1, &gloveEbo_);
        glBindVertexArray(gloveVao_);
        glBindBuffer(GL_ARRAY_BUFFER, gloveVbo_);
        glBufferData(GL_ARRAY_BUFFER, vs.size() * sizeof(GV), vs.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gloveEbo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, is.size() * sizeof(uint32_t), is.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GV), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GV), (void*)(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GV), (void*)(6 * sizeof(float)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GV), (void*)(8 * sizeof(float)));
        glBindVertexArray(0);
    }
    guideHudTex_ = loadPng(assets, "textures/guide_hud_zh.png", false, true, true);
    vignetteTex_ = loadPng(assets, "textures/ui_vignette.png", false, true, true);
    speedTex_ = loadPng(assets, "textures/ui_speed.png", false, true, true);
    whiteTex_ = makeWhiteTexture();
    particleTex_[0] = loadPng(assets, "textures/vfx_dust.png", false, true, true);
    particleTex_[1] = loadPng(assets, "textures/vfx_mud.png", false, true, true);
    particleTex_[2] = loadPng(assets, "textures/vfx_streak.png", false, true, true);
    particleTex_[3] = loadPng(assets, "textures/vfx_leaf.png", false, true, true);
    particleTex_[4] = loadPng(assets, "textures/vfx_confetti.png", false, true, true);

    // Procedural 128x128 knobby MTB tire tread pattern for crisp realistic ground tracks
    {
        constexpr int kS = 128;
        std::vector<unsigned char> px(kS * kS * 4, 0);
        for (int y = 0; y < kS; ++y) {
            float v = (y + 0.5f) / kS;
            for (int x = 0; x < kS; ++x) {
                float u = (x + 0.5f) / kS;
                float edgeMask = std::max(0.0f, 1.0f - std::pow(std::fabs(u - 0.5f) * 2.0f, 4.0f));
                float alpha = 0.22f * edgeMask;
                float cPhase = std::fmod(v * 6.0f, 1.0f);
                if (std::fabs(u - 0.5f) < 0.16f && cPhase > 0.28f && cPhase < 0.72f) alpha = 0.88f;
                float sPhaseL = std::fmod(v * 6.0f + 0.25f, 1.0f);
                float sPhaseR = std::fmod(v * 6.0f + 0.75f, 1.0f);
                if (u > 0.14f && u < 0.31f && sPhaseL > 0.24f && sPhaseL < 0.74f) alpha = 0.82f;
                if (u > 0.69f && u < 0.86f && sPhaseR > 0.24f && sPhaseR < 0.74f) alpha = 0.82f;
                size_t idx = (size_t)(y * kS + x) * 4;
                px[idx + 0] = 255;
                px[idx + 1] = 255;
                px[idx + 2] = 255;
                px[idx + 3] = (unsigned char)clampf(alpha * 255.0f, 0.0f, 255.0f);
            }
        }
        glGenTextures(1, &tireTex_);
        glBindTexture(GL_TEXTURE_2D, tireTex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kS, kS, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    float verts[] = {-1, -1, 3, -1, -1, 3};
    float quad[] = {-1, -1, 1, -1, 1, 1, -1, 1};
    glGenVertexArrays(1, &skyVao_);
    glGenBuffers(1, &skyVbo_);
    glBindVertexArray(skyVao_);
    glBindBuffer(GL_ARRAY_BUFFER, skyVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &overlayVao_);
    glGenBuffers(1, &overlayVbo_);
    glBindVertexArray(overlayVao_);
    glBindBuffer(GL_ARRAY_BUFFER, overlayVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &particleVao_);
    glGenBuffers(1, &particleVbo_);
    glBindVertexArray(particleVao_);
    glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(5 * sizeof(float)));
    glBindVertexArray(0);

    glGenVertexArrays(1, &tireVao_);
    glGenBuffers(1, &tireVbo_);
    glBindVertexArray(tireVao_);
    glBindBuffer(GL_ARRAY_BUFFER, tireVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(5 * sizeof(float)));
    glBindVertexArray(0);
    tireVerts_.reserve(320 * 6);

    glGenVertexArrays(1, &uiVao_);
    glGenBuffers(1, &uiVbo_);
    glBindVertexArray(uiVao_);
    glBindBuffer(GL_ARRAY_BUFFER, uiVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex), (void*)(5 * sizeof(float)));
    glBindVertexArray(0);
}

void Renderer::buildWorldInstances(const TrackData& track) {
    std::unordered_map<uint64_t, std::vector<std::pair<int, Mat4>>> buckets;
    for (size_t i = 0; i < world_.nodes.size(); ++i) {
        const Node& n = world_.nodes[i];
        if (n.mesh < 0 || n.dynamic) continue;
        if (n.mesh >= (int)world_.meshes.size()) continue;
        Mat4 wm = wWorld_[i];
        const auto& mesh = world_.meshes[n.mesh];
        Vec3 pos{wm.at(0, 3), wm.at(1, 3), wm.at(2, 3)};
        if (mesh.bounds.valid) {
            Vec3 lc = (mesh.bounds.mn + mesh.bounds.mx) * 0.5f;
            pos = wm.transformPoint(lc);
        }
        int chunk = (n.name.find("Horizon") != std::string::npos) ? -999 : track.chunkAt(pos);
        uint64_t key = ((uint64_t)n.mesh << 32) | (uint32_t)(chunk + 1000);
        buckets[key].push_back({n.mesh, wm});
    }
    LOGI("Instance buckets: %d", (int)buckets.size());
    for (auto& kv : buckets) {
        InstanceGroup g;
        g.mesh = (int)(kv.first >> 32);
        g.chunk = (int)(kv.first & 0xFFFFFFFF) - 1000;
        g.count = (int)kv.second.size();
        const auto& mesh = world_.meshes[g.mesh];
        std::vector<float> mats;
        mats.reserve((size_t)g.count * 16);
        for (auto& inst : kv.second) {
            const Mat4& m = inst.second;
            for (int k = 0; k < 16; ++k) mats.push_back(m.m[k]);
            // update bounds
            if (mesh.bounds.valid) {
                const Vec3& mn = mesh.bounds.mn;
                const Vec3& mx = mesh.bounds.mx;
                for (int c = 0; c < 8; ++c) {
                    Vec3 p{(c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z};
                    g.bounds.add(m.transformPoint(p));
                }
            }
        }
        glGenBuffers(1, &g.instVbo);
        glBindBuffer(GL_ARRAY_BUFFER, g.instVbo);
        glBufferData(GL_ARRAY_BUFFER, mats.size() * sizeof(float), mats.data(), GL_STATIC_DRAW);
        for (const auto& part : mesh.parts) {
            GLuint vao = 0;
            glGenVertexArrays(1, &vao);
            glBindVertexArray(vao);
            glBindBuffer(GL_ARRAY_BUFFER, part.vbo);
            const int stride = 12 * sizeof(float);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, part.ibo);
            glBindBuffer(GL_ARRAY_BUFFER, g.instVbo);
            for (int a = 0; a < 4; ++a) {
                glEnableVertexAttribArray(4 + a);
                glVertexAttribPointer(4 + a, 4, GL_FLOAT, GL_FALSE, 16 * sizeof(float),
                                      (void*)(a * 4 * sizeof(float)));
                glVertexAttribDivisor(4 + a, 1);
            }
            glBindVertexArray(0);
            g.vaos.push_back(vao);
        }
        groups_.push_back(std::move(g));
    }
    LOGI("Instance groups: %d", (int)groups_.size());
    for (size_t i = 0; i < world_.materials.size(); ++i) {
        auto& m = world_.materials[i];
        if (i < 40) LOGI("WMAT %zu %s tex=%u nrm=%u base=%.2f,%.2f,%.2f alpha=%d", i,
                         m.name.c_str(), m.tex, m.normalTex, m.baseColor.x, m.baseColor.y,
                         m.baseColor.z, m.alphaClip);
    }
    for (size_t i = 0; i < bike_.materials.size(); ++i) {
        auto& m = bike_.materials[i];
        LOGI("BMAT %zu %s tex=%u nrm=%u base=%.2f,%.2f,%.2f alpha=%d", i,
             m.name.c_str(), m.tex, m.normalTex, m.baseColor.x, m.baseColor.y, m.baseColor.z,
             m.alphaClip);
    }
    for (size_t i = 0; i < world_.nodes.size(); ++i) {
        const std::string& nm = world_.nodes[i].name;
        if (nm == "terrain_00" || nm == "trail_00" || nm.find("Tree_0000") == 0 ||
            nm.find("ConiferA") == 0 || nm.find("StartGate") == 0) {
            Mat4& m = wWorld_[i];
            int mi = world_.nodes[i].mesh;
            LOGI("NODE %s pos %.1f %.1f %.1f mesh %d parts %d", nm.c_str(),
                 m.at(0,3), m.at(1,3), m.at(2,3), mi,
                 (mi >= 0 && mi < (int)world_.meshes.size()) ? (int)world_.meshes[mi].parts.size() : -1);
            if (mi >= 0 && mi < (int)world_.meshes.size()) {
                auto& b = world_.meshes[mi].bounds;
                LOGI("  BOUNDS %.1f %.1f %.1f .. %.1f %.1f %.1f", b.mn.x, b.mn.y, b.mn.z,
                     b.mx.x, b.mx.y, b.mx.z);
            }
        }
    }
}

void Renderer::updateParticles(const Game& game, float dt) {
    dt = clampf(dt, 0.0f, 0.05f);
    int phase = (int)game.race.phase;
    auto sp = track_ ? track_->sample(game.bike.s) : TrackSample{};
    Vec3 fwd = normalize(sp.tan);
    Vec3 right = normalize(sp.right);
    Vec3 up{0, 1, 0};
    auto addParticle = [&](const Vec3& p, const Vec3& v, float life, float size, Vec4 col, int type) {
        if (particles_.size() >= 700) return;
        Particle q;
        q.pos = p;
        q.vel = v;
        q.life = q.maxLife = life;
        q.size = size;
        q.color = col;
        q.type = type;
        particles_.push_back(q);
    };
    if (phase == (int)RacePhase::Finished && prevParticlePhase_ != phase) {
        Vec3 center = game.bike.eyeWorld + fwd * 3.0f;
        for (int i = 0; i < 90; ++i) {
            float a = (rand() / (float)RAND_MAX) * 2 * kPi;
            Vec3 v{std::cos(a) * 2.5f, 2.0f + (rand() / (float)RAND_MAX) * 3.0f,
                   std::sin(a) * 2.5f};
            addParticle(center + Vec3{0, 1.5f, 0}, v, 2.5f, 0.16f,
                        {0.8f + 0.2f * (rand() / (float)RAND_MAX), 0.5f, 0.2f, 1}, 4);
        }
    }
    if (phase == (int)RacePhase::Crashed && prevParticlePhase_ != phase) {
        Vec3 center = game.bike.eyeWorld + fwd * 1.0f - up * 1.2f;
        for (int i = 0; i < 40; ++i) {
            Vec3 v{(rand() / (float)RAND_MAX - 0.5f) * 3.0f, 1.0f + (rand()/(float)RAND_MAX)*2.5f,
                   (rand() / (float)RAND_MAX - 0.5f) * 3.0f};
            addParticle(center, v, 1.4f, 0.35f, {0.6f, 0.48f, 0.34f, 0.45f}, 0);
        }
    }
    prevParticlePhase_ = phase;
    if (phase == (int)RacePhase::Menu) {
        particles_.clear();
        return;
    }
    if (phase == (int)RacePhase::Racing) {
        // Landing dust/snow/water burst when tires touch down from a jump
        if (game.bike.grounded && !prevGrounded_ && game.bike.speed > 4.0f) {
            Vec3 base = game.bike.eyeWorld - up * 1.28f;
            Vec4 burstCol = game.bike.inWater ? Vec4{0.78f, 0.94f, 1.0f, 0.78f}
                            : (game.bike.biome == 0 ? Vec4{0.90f, 0.92f, 0.96f, 0.55f}
                                                    : Vec4{0.68f, 0.54f, 0.38f, 0.55f});
            for (int i = 0; i < 18; ++i) {
                float a = (i / 18.0f) * 2.0f * kPi;
                Vec3 dir{std::cos(a), 0.35f + (rand() / (float)RAND_MAX) * 0.4f, std::sin(a)};
                addParticle(base + dir * 0.25f, dir * (1.8f + rand() / (float)RAND_MAX * 2.2f),
                            0.55f + rand() / (float)RAND_MAX * 0.35f, 0.28f, burstCol, 0);
            }
        }
        prevGrounded_ = game.bike.grounded;
        float speed = game.bike.speed;
        if (game.bike.grounded && speed > 2.0f) {
            float rate = speed * 1.8f + game.bike.brake * 16.0f + std::fabs(game.bike.steer) * 4.0f;
            particleAccum_ += dt * rate;
            while (particleAccum_ >= 1.0f) {
                particleAccum_ -= 1.0f;
                float sgn = (rand() / (float)RAND_MAX - 0.5f);
                Vec3 p = game.bike.eyeWorld - fwd * (0.45f + rand() / (float)RAND_MAX * 0.4f)
                         - up * 1.28f + right * sgn * 0.35f;
                Vec3 v = fwd * - (1.5f + rand() / (float)RAND_MAX * 2.5f) +
                         up * (0.4f + rand() / (float)RAND_MAX * 0.8f) +
                         right * sgn * 1.2f;
                Vec4 sprayCol{0.62f, 0.53f, 0.40f, 0.34f};
                float spraySize = 0.16f + rand() / (float)RAND_MAX * 0.30f;
                if (game.bike.inWater) {
                    sprayCol = {0.72f, 0.92f, 1.0f, 0.72f};
                    spraySize *= 1.35f;
                    v.y += 1.4f;
                } else if (game.bike.biome == 0) {
                    sprayCol = {0.86f, 0.88f, 0.92f, 0.42f};
                } else if (game.bike.biome == 2) {
                    sprayCol = {0.78f, 0.42f, 0.24f, 0.46f};
                    spraySize *= 1.25f;
                }
                if (game.bike.skid > 0.30f) {
                    sprayCol.w = std::min(0.82f, sprayCol.w + 0.24f);
                    spraySize *= 1.25f;
                }
                addParticle(p, v, 0.75f + rand() / (float)RAND_MAX * 0.85f, spraySize, sprayCol, 0);
                if (game.bike.brake > 0.15f && (rand() % 3) == 0) {
                    addParticle(p, v * 0.7f, 0.6f,
                                0.08f + rand() / (float)RAND_MAX * 0.10f,
                                {0.25f, 0.18f, 0.12f, 0.55f}, 1);
                }
            }
        }
        bool boosting = game.bike.boostTimer > 0.0f;
        if (speed > 6.5f || boosting) {
            float rate = std::max(0.0f, (speed - 6.5f) * 2.8f) + (boosting ? 32.0f : 0.0f);
            streakAccum_ += dt * rate;
            while (streakAccum_ >= 1.0f) {
                streakAccum_ -= 1.0f;
                float side = (rand() % 2 == 0) ? -1.0f : 1.0f;
                Vec3 p = game.bike.eyeWorld - fwd * (1.2f + rand() / (float)RAND_MAX * 3.5f)
                         + right * side * (0.65f + rand() / (float)RAND_MAX * 1.05f)
                         + up * ((rand() / (float)RAND_MAX - 0.5f) * 0.9f);
                Vec3 v = fwd * -(6.5f + rand() / (float)RAND_MAX * 8.0f);
                Vec4 col = boosting ? Vec4{0.35f, 0.92f, 1.0f, 0.34f}
                                    : Vec4{0.85f, 0.90f, 1.0f, 0.22f};
                addParticle(p, v, 0.20f, 0.55f + rand() / (float)RAND_MAX * 0.55f, col, 2);
            }
        }
        leafAccum_ += dt;
        if (leafAccum_ > 1.8f) {
            leafAccum_ = 0;
            Vec3 p = game.bike.eyeWorld - fwd * (2.0f + rand() / (float)RAND_MAX * 4.0f)
                     + right * ((rand() / (float)RAND_MAX - 0.5f) * 4.0f)
                     + up * (1.5f + rand() / (float)RAND_MAX * 3.0f);
            addParticle(p, {0.4f, -0.4f, 0.2f}, 3.5f, 0.10f, {0.8f, 0.7f, 0.3f, 1}, 3);
        }
    }
    for (auto& p : particles_) {
        p.life -= dt;
        p.pos += p.vel * dt;
        if (p.type == 0) { p.vel.y -= 1.2f * dt; p.size += dt * 0.35f; }
        else if (p.type == 1) { p.vel.y -= 6.0f * dt; }
        else if (p.type == 3) { p.vel.y -= 1.5f * dt; p.vel.x += std::sin(p.life * 4.0f) * dt; }
        else if (p.type == 4) { p.vel.y -= 5.0f * dt; }
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                   [](const Particle& p) { return p.life <= 0; }),
                     particles_.end());
}

void Renderer::updateTireTracks(const Game& game) {
    if (!track_ || game.race.phase == RacePhase::Menu || game.race.phase == RacePhase::Countdown) {
        tireVerts_.clear();
        hasLastTire_ = false;
        return;
    }
    if (!game.bike.grounded || game.bike.speed < 0.8f || game.race.phase != RacePhase::Racing) {
        hasLastTire_ = false;
        return;
    }
    float rearS = std::max(0.0f, game.bike.s - 0.65f);
    auto smp = track_->sample(rearS);
    Vec3 right = normalize(smp.right);
    Vec3 p = track_->worldPoint(rearS, game.bike.lat, 0.028f);
    if (!hasLastTire_) {
        lastTirePos_ = p;
        lastTireRight_ = right;
        tireVCoord_ = 0.0f;
        hasLastTire_ = true;
        return;
    }
    Vec3 diff = p - lastTirePos_;
    float dist2 = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
    if (dist2 < 0.14f) return;
    if (dist2 > 25.0f) {
        lastTirePos_ = p;
        lastTireRight_ = right;
        return;
    }
    float segLen = std::sqrt(dist2);
    float v0 = tireVCoord_;
    float v1 = tireVCoord_ + segLen * 1.45f;
    tireVCoord_ = v1;

    float hw = 0.072f + game.bike.skid * 0.085f;
    float alpha = 0.42f + game.bike.skid * 0.48f;
    Vec4 col = game.bike.inWater
                   ? Vec4{0.82f, 0.95f, 1.0f, 0.48f}
                   : (game.bike.biome == 0
                          ? Vec4{0.16f, 0.18f, 0.21f, alpha}
                          : (game.bike.biome == 2
                                 ? Vec4{0.22f, 0.10f, 0.05f, alpha}
                                 : Vec4{0.10f, 0.07f, 0.045f, alpha}));

    Vec3 a0 = lastTirePos_ - lastTireRight_ * hw;
    Vec3 a1 = lastTirePos_ + lastTireRight_ * hw;
    Vec3 b0 = p - right * hw;
    Vec3 b1 = p + right * hw;
    UiVertex q[6] = {
        {a0.x, a0.y, a0.z, 0, v0, col.x, col.y, col.z, col.w},
        {a1.x, a1.y, a1.z, 1, v0, col.x, col.y, col.z, col.w},
        {b1.x, b1.y, b1.z, 1, v1, col.x, col.y, col.z, col.w},
        {a0.x, a0.y, a0.z, 0, v0, col.x, col.y, col.z, col.w},
        {b1.x, b1.y, b1.z, 1, v1, col.x, col.y, col.z, col.w},
        {b0.x, b0.y, b0.z, 0, v1, col.x, col.y, col.z, col.w},
    };
    constexpr size_t kMaxVerts = 360 * 6;
    if (tireVerts_.size() + 6 > kMaxVerts) {
        tireVerts_.erase(tireVerts_.begin(), tireVerts_.begin() + 60 * 6);
    }
    tireVerts_.insert(tireVerts_.end(), std::begin(q), std::end(q));
    glBindBuffer(GL_ARRAY_BUFFER, tireVbo_);
    if (tireVboCap_ < kMaxVerts) {
        glBufferData(GL_ARRAY_BUFFER, kMaxVerts * sizeof(UiVertex), nullptr, GL_DYNAMIC_DRAW);
        tireVboCap_ = kMaxVerts;
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, tireVerts_.size() * sizeof(UiVertex), tireVerts_.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    lastTirePos_ = p;
    lastTireRight_ = right;
}

void Renderer::drawTireTracks(const Mat4& viewProj) {
    if (tireVerts_.empty()) return;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progUi_);
    glUniformMatrix4fv(loc(progUi_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform1i(loc(progUi_, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tireTex_ ? tireTex_ : whiteTex_);
    glBindVertexArray(tireVao_);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)tireVerts_.size());
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}


void Renderer::drawHands(const Mat4& viewProj, const Vec3& camPos, const Game& game) {
    if (!gloveVao_) return;
    glUseProgram(progLit_);
    glUniformMatrix4fv(loc(progLit_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform3f(loc(progLit_, "uSunDir"), sunDir_.x, sunDir_.y, sunDir_.z);
    glUniform3f(loc(progLit_, "uSunColor"), sunColor_.x, sunColor_.y, sunColor_.z);
    glUniform3f(loc(progLit_, "uAmbSky"), 0.64f, 0.70f, 0.76f);
    glUniform3f(loc(progLit_, "uAmbGround"), 0.22f, 0.20f, 0.17f);
    glUniform3f(loc(progLit_, "uFogColor"), fogColor_.x, fogColor_.y, fogColor_.z);
    glUniform1f(loc(progLit_, "uFogDensity"), 0.0011f);
    glUniform3f(loc(progLit_, "uCamPos"), camPos.x, camPos.y, camPos.z);
    glUniform3f(loc(progLit_, "uHeadlightPos"), headlightPos_.x, headlightPos_.y, headlightPos_.z);
    glUniform3f(loc(progLit_, "uHeadlightDir"), headlightDir_.x, headlightDir_.y, headlightDir_.z);
    glUniform1f(loc(progLit_, "uHeadlightOn"), headlightOn_);
    glUniform1i(loc(progLit_, "uTex"), 0);
    glUniform1f(loc(progLit_, "uRoughness"), 0.52f);
    glUniform1f(loc(progLit_, "uMetallic"), 0.12f);
    glUniform1f(loc(progLit_, "uAlphaClip"), 0.0f);
    glUniform1f(loc(progLit_, "uHasNormal"), 0.0f);
    glUniform1f(loc(progLit_, "uDetail"), 0.0f);
    glUniform1f(loc(progLit_, "uShadowEnabled"), 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gloveTex_ ? gloveTex_ : whiteTex_);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(gloveVao_);

    bool inMenuLike = (game.race.phase == RacePhase::Menu ||
                       game.race.phase == RacePhase::Paused ||
                       game.race.phase == RacePhase::Finished);
    for (int i = 0; i < 2; ++i) {
        Mat4 model = Mat4::identity();
        float em = 0.0f;
        Vec4 col{1.0f, 1.0f, 1.0f, 1.0f};
        if (inMenuLike) {
            if (!game.bike.handTracked[i]) continue;
            model = game.bike.riderRoot * Mat4::translation(game.bike.handLocalPos[i]) *
                    Mat4::rotateX(-0.35f);
            float p = clampf(game.bike.handPinch[i], 0.0f, 1.0f);
            em = p * 0.55f;
            col = {1.0f - p * 0.35f, 0.92f + p * 0.08f, 0.85f + p * 0.15f, 1.0f};
        } else {
            float side = (i == 0) ? -0.34f : 0.34f;
            float y = 0.93f - game.bike.forkComp * 0.08f + game.bike.handPostureVis * 0.03f;
            float z = -0.42f;
            model = game.bike.bikeRoot * Mat4::rotateY(-game.bike.steer * 0.55f) *
                    Mat4::translation({side, y, z}) * Mat4::rotateX(-0.22f);
        }
        glUniformMatrix4fv(loc(progLit_, "uModel"), 1, GL_FALSE, model.m);
        glUniform4f(loc(progLit_, "uBaseColor"), col.x, col.y, col.z, col.w);
        glUniform1f(loc(progLit_, "uEmissive"), em);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, nullptr);
    }
    glBindVertexArray(0);
}

void Renderer::drawParticles(const Mat4& viewProj, const Mat4& viewMat) {
    if (particles_.empty() || !progParticle_) return;
    Mat4 cam = viewMat.inverseRigid();
    Vec3 right = cam.transformDir({1, 0, 0});
    Vec3 up = cam.transformDir({0, 1, 0});
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUseProgram(progParticle_);
    glUniformMatrix4fv(loc(progParticle_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform1i(loc(progParticle_, "uTex"), 0);
    glBindVertexArray(particleVao_);
    int totalDrawn = 0;
    for (int type = 0; type < 5; ++type) {
        auto& verts = particleVerts_;
        verts.clear();
        for (auto& p : particles_) {
            if (p.type != type) continue;
            float sx = p.size, sy = p.size;
            if (type == 2) { sx = p.size * 2.2f; sy = p.size * 0.09f; }
            if (type == 4) { sx = p.size * 0.8f; sy = p.size * 0.45f; }
            Vec3 p0 = p.pos - right * sx - up * sy;
            Vec3 p1 = p.pos + right * sx - up * sy;
            Vec3 p2 = p.pos + right * sx + up * sy;
            Vec3 p3 = p.pos - right * sx + up * sy;
            float alpha = p.color.w * clampf(p.life / std::max(0.01f, p.maxLife * 0.4f), 0, 1);
            Vec4 c{p.color.x, p.color.y, p.color.z, alpha};
            UiVertex q[6] = {
                {p0.x, p0.y, p0.z, 0, 1, c.x, c.y, c.z, c.w},
                {p1.x, p1.y, p1.z, 1, 1, c.x, c.y, c.z, c.w},
                {p2.x, p2.y, p2.z, 1, 0, c.x, c.y, c.z, c.w},
                {p0.x, p0.y, p0.z, 0, 1, c.x, c.y, c.z, c.w},
                {p2.x, p2.y, p2.z, 1, 0, c.x, c.y, c.z, c.w},
                {p3.x, p3.y, p3.z, 0, 0, c.x, c.y, c.z, c.w},
            };
            verts.insert(verts.end(), std::begin(q), std::end(q));
        }
        if (verts.empty()) continue;
        glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
        if (verts.size() > particleVboCap_) {
            particleVboCap_ = std::max(verts.size(), size_t(2048));
            glBufferData(GL_ARRAY_BUFFER, particleVboCap_ * sizeof(UiVertex), nullptr, GL_DYNAMIC_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, verts.size() * sizeof(UiVertex), verts.data());
        glEnable(GL_BLEND);
        if (type == 2) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, particleTex_[type]);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)verts.size());
        totalDrawn += (int)verts.size();
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

void Renderer::applyWorldAnimation(float time) {
    if (animatedWorldNodes_.empty()) return;
    for (int idx : animatedWorldNodes_) {
        auto& n = world_.nodes[idx];
        n.t = n.baseT;
        n.r = n.baseR;
        n.s = n.baseS;
    }
    for (auto& anim : world_.animations) {
        if (anim.duration <= 0.001f) continue;
        float t = std::fmod(time, anim.duration);
        for (auto& ch : anim.channels) applyChannelToNode(world_, ch, t);
    }
    for (int idx : animatedWorldNodes_) {
        wLocal_[idx] = composeNode(world_.nodes[idx], true);
    }
    for (int r : dynamicWorldRoots_) world_.computeWorld(r, wLocal_, wWorld_);
}

void Renderer::applyBikeAnimation(const Game& game, float time) {
    for (size_t i = 0; i < bike_.nodes.size(); ++i) {
        auto& n = bike_.nodes[i];
        n.t = n.baseT;
        n.r = n.baseR;
        n.s = n.baseS;
        bLocal_[i] = n.baseLocal;
    }
    auto playIdx = [&](int idx, float t, bool loop) {
        if (idx < 0) return;
        auto& anim = bike_.animations[idx];
        if (anim.duration <= 0.001f) return;
        if (loop) t = std::fmod(t, anim.duration);
        for (auto& ch : anim.channels) applyChannelToNode(bike_, ch, t);
    };
    if (bikeAnimSteer_ >= 0) {
        float dur = bike_.animations[bikeAnimSteer_].duration;
        playIdx(bikeAnimSteer_, (1.0f - clampf(game.bike.steer, -1, 1)) * 0.5f * dur, false);
    }
    if (bikeAnimFork_ >= 0) {
        float dur = bike_.animations[bikeAnimFork_].duration;
        playIdx(bikeAnimFork_, clampf(game.bike.forkComp, 0, 1) * 0.85f * dur, false);
    }
    if (bikeAnimWheel_ >= 0) {
        float dur = bike_.animations[bikeAnimWheel_].duration;
        float phase = std::fmod(game.bike.wheelSpin, 2.0f * kPi) / (2.0f * kPi);
        playIdx(bikeAnimWheel_, phase * dur, false);
    }
    if (bikeAnimBrakeR_ >= 0) {
        float dur = bike_.animations[bikeAnimBrakeR_].duration;
        playIdx(bikeAnimBrakeR_, clampf(game.bike.brake, 0, 1) * 0.5f * dur, false);
    }
    if (bikeAnimBrakeL_ >= 0) {
        float dur = bike_.animations[bikeAnimBrakeL_].duration;
        float lPull = game.bike.boostTimer > 0.0f ? 0.45f : (game.bike.brake * 0.30f);
        playIdx(bikeAnimBrakeL_, lPull * dur, false);
    }
    playIdx(bikeAnimIdle_, time, true);
    for (size_t i = 0; i < bike_.nodes.size(); ++i) {
        if (bike_.nodes[i].animated) bLocal_[i] = composeNode(bike_.nodes[i], true);
    }
    for (int r : bike_.roots) bike_.computeWorld(r, bLocal_, bWorld_);
}

void Renderer::update(const Game& game, float time, const Mat4& headWorld) {
    applyWorldAnimation(time);
    applyBikeAnimation(game, time);
    float pdt = (lastUpdateTime_ < 0) ? 1.0f / 60.0f : clampf(time - lastUpdateTime_, 0.0f, 0.05f);
    lastUpdateTime_ = time;
    skyMode_ = game.race.stageIndex;
    skyTime_ = time;
    headlightOn_ = (game.race.stageIndex == 4) ? 1.0f : 0.0f;
    headlightPos_ = game.bike.bikeRoot.transformPoint({0.0f, 1.05f, -0.42f});
    Vec3 hEnd = game.bike.bikeRoot.transformPoint({0.0f, 0.72f, -1.42f});
    headlightDir_ = normalize(hEnd - headlightPos_);
    updateParticles(game, pdt);
    updateTireTracks(game);
    Vec3 targetFog{0.20f, 0.27f, 0.36f};
    Vec3 targetSun{1.90f, 1.65f, 1.35f};
    if (game.race.stageIndex == 4) {
        targetFog = {0.06f, 0.10f, 0.17f};
        targetSun = {0.82f, 0.96f, 1.24f};
    } else if (game.bike.biome == 0) {
        targetFog = {0.20f, 0.27f, 0.38f};
        targetSun = {1.85f, 1.65f, 1.42f};
    } else if (game.bike.biome == 1) {
        targetFog = {0.16f, 0.22f, 0.20f};
        targetSun = {2.05f, 1.68f, 1.18f};
    } else if (game.bike.biome == 2) {
        targetFog = {0.32f, 0.19f, 0.13f};
        targetSun = {2.35f, 1.52f, 0.96f};
    } else {
        targetFog = {0.18f, 0.25f, 0.28f};
        targetSun = {1.90f, 1.68f, 1.32f};
    }
    float ft = clampf(pdt * 1.8f, 0.0f, 1.0f);
    fogColor_ = fogColor_ * (1.0f - ft) + targetFog * ft;
    sunColor_ = sunColor_ * (1.0f - ft) + targetSun * ft;
    // ---- build UI geometry ----
    uiVerts_.clear();
    uiBatches_.clear();
    // World-anchored UI relative to gravity-level riderRoot (eliminates face-glued head-lock vertigo!)
    auto panelAt = [&](float x, float y, float z, float tilt) {
        Mat4 p = game.bike.riderRoot * Mat4::translation({x, y, z});
        if (tilt != 0) p = p * Mat4::rotateX(tilt);
        return p;
    };
    auto fmtTime = [](float t) {
        if (t <= 0) return std::string("--:--.--");
        int m = (int)(t / 60);
        float s = t - m * 60;
        char buf[32];
        snprintf(buf, sizeof(buf), "%d:%05.2f", m, s);
        return std::string(buf);
    };
    auto fmtClock = [](float t) {
        int m = (int)(t / 60);
        float s = t - m * 60;
        char buf[32];
        snprintf(buf, sizeof(buf), "%d:%05.2f", m, s);
        return std::string(buf);
    };

    if (game.race.phase == RacePhase::Menu) {
        Mat4 p = panelAt(0, 0.12f, -2.75f, 0.0f);
        addUiQuad(panelTex_, p, -1.50f, -0.96f, 1.50f, 0.96f, 0, 0, 1, 1, {1, 1, 1, 1});
        addUiImage(p, logoTex_, -0.62f, 0.36f, 1.24f, 0.52f);

        char careerBuf[48];
        snprintf(careerBuf, sizeof(careerBuf), "CAREER  %d PTS", game.race.careerPoints);
        addUiText(p, careerBuf, 0.96f, 0.72f, 0.048f, {1.0f, 0.82f, 0.24f, 1}, 1);

        bool stgOk = game.isStageUnlocked(game.race.stageIndex);
        bool bikeOk = game.isBikeUnlocked(game.race.bikeIndex);

        // Stage selector + best time / lock pill
        addUiQuad(whiteTex_, p, -1.26f, 0.18f, 1.26f, 0.34f, 0, 0, 1, 1,
                  {0.03f, 0.06f, 0.09f, 0.82f});
        addUiQuad(whiteTex_, p, -1.26f, 0.332f, 1.26f, 0.34f, 0, 0, 1, 1,
                  stgOk ? Vec4{0.22f, 0.84f, 0.98f, 0.75f} : Vec4{0.98f, 0.42f, 0.18f, 0.85f});
        addUiQuad(whiteTex_, p, 0.236f, 0.20f, 0.244f, 0.32f, 0, 0, 1, 1,
                  {0.35f, 0.45f, 0.52f, 0.55f});
        addUiText(p, std::string("<  ") + game.stageName() + "  >", -0.50f, 0.258f, 0.050f,
                  stgOk ? Vec4{0.32f, 0.94f, 1.0f, 1} : Vec4{1.0f, 0.56f, 0.30f, 1}, 1);
        if (stgOk) {
            addUiText(p, "BEST  " + fmtTime(game.currentBestTime()), 0.74f, 0.258f, 0.048f,
                      {1.0f, 1.0f, 1.0f, 1}, 1);
        } else {
            char lk[32];
            snprintf(lk, sizeof(lk), "LOCKED  %d PTS", game.stageUnlockCost(game.race.stageIndex));
            addUiText(p, lk, 0.74f, 0.258f, 0.046f, {1.0f, 0.48f, 0.22f, 1}, 1);
        }

        // Bike selector + unlock status pill
        addUiQuad(whiteTex_, p, -1.26f, 0.01f, 1.26f, 0.16f, 0, 0, 1, 1,
                  {0.03f, 0.06f, 0.09f, 0.82f});
        addUiQuad(whiteTex_, p, 0.236f, 0.03f, 0.244f, 0.14f, 0, 0, 1, 1,
                  {0.35f, 0.45f, 0.52f, 0.55f});
        addUiText(p, std::string("BIKE: ") + game.bikeName(), -0.50f, 0.085f, 0.046f,
                  bikeOk ? Vec4{0.96f, 0.84f, 0.36f, 1} : Vec4{1.0f, 0.52f, 0.26f, 1}, 1);
        if (bikeOk) {
            addUiText(p, "RAISE/LOWER: BIKE", 0.74f, 0.085f, 0.040f, {0.68f, 0.86f, 0.92f, 1}, 1);
        } else {
            char lk[32];
            snprintf(lk, sizeof(lk), "LOCKED  %d PTS", game.bikeUnlockCost(game.race.bikeIndex));
            addUiText(p, lk, 0.74f, 0.085f, 0.044f, {1.0f, 0.48f, 0.22f, 1}, 1);
        }

        // Compact Bike Stat Bars (SPD / ACC / AIR)
        constexpr float kSpd[6] = {0.72f, 0.94f, 0.68f, 0.80f, 0.78f, 1.00f};
        constexpr float kAcc[6] = {0.68f, 0.64f, 0.82f, 0.98f, 0.74f, 0.94f};
        constexpr float kAir[6] = {0.74f, 0.62f, 0.98f, 0.72f, 0.92f, 0.96f};
        int bi = std::max(0, std::min(5, game.race.bikeIndex));
        auto drawStat = [&](const char* lbl, float val, float x0) {
            addUiText(p, lbl, x0, -0.028f, 0.030f, {0.72f, 0.84f, 0.90f, 1}, 0);
            addUiQuad(whiteTex_, p, x0 + 0.14f, -0.038f, x0 + 0.56f, -0.018f, 0, 0, 1, 1, {0.10f, 0.14f, 0.18f, 0.90f});
            addUiQuad(whiteTex_, p, x0 + 0.14f, -0.036f, x0 + 0.14f + 0.42f * val, -0.020f, 0, 0, 1, 1, {0.26f, 0.92f, 0.98f, 1.0f});
        };
        drawStat("SPD", kSpd[bi], -1.10f);
        drawStat("ACC", kAcc[bi], -0.32f);
        drawStat("AIR", kAir[bi],  0.46f);

        // Illustrated 4-card Chinese gesture guide
        addUiImage(p, helpTex_, -1.24f, -0.61f, 2.48f, 0.54f);
        if (game.race.calloutTimer > 0 && !game.race.calloutText.empty()) {
            addUiQuad(whiteTex_, p, -0.88f, -0.02f, 0.88f, 0.10f, 0, 0, 1, 1, {0.16f, 0.03f, 0.02f, 0.92f});
            addUiText(p, game.race.calloutText, 0, 0.04f, 0.048f, game.race.calloutColor, 1);
        }

        // Primary CTA pill + gaze dwell progress
        addUiQuad(whiteTex_, p, -0.98f, -0.755f, 0.98f, -0.635f, 0, 0, 1, 1,
                  {0.98f, 0.44f, 0.08f, 0.20f});
        addUiQuad(whiteTex_, p, -0.98f, -0.640f, 0.98f, -0.635f, 0, 0, 1, 1,
                  {1.0f, 0.56f, 0.14f, 0.92f});
        addUiText(p, "PINCH, LOOK CENTER, OR PRESS A TO DROP IN", 0, -0.688f, 0.050f,
                  {1.0f, 0.64f, 0.20f, 1}, 1);
        if (game.race.gazeDwell > 0.01f) {
            float dw = clampf(game.race.gazeDwell, 0.0f, 1.0f);
            addUiQuad(whiteTex_, p, -0.64f, -0.746f, 0.64f, -0.726f, 0, 0, 1, 1,
                      {0.12f, 0.18f, 0.22f, 0.92f});
            addUiQuad(whiteTex_, p, -0.64f, -0.744f, -0.64f + 1.28f * dw, -0.728f, 0, 0, 1, 1,
                      {0.25f, 0.94f, 1.0f, 1.0f});
        }

        std::string trackLine = std::string("HANDS ") +
                                (game.bike.handControlActive ? "TRACKED" : "WAITING") +
                                "  |  EYE GAZE " +
                                (game.bike.eyeTrackingActive ? "ACTIVE" : "READY") +
                                "  |  COMFORT " + game.comfortName() +
                                "  |  B: STAGE   GRIP: COMFORT";
        addUiText(p, trackLine, 0, -0.822f, 0.037f,
                  game.bike.handControlActive ? Vec4{0.34f, 0.96f, 0.62f, 1}
                                              : Vec4{0.42f, 0.92f, 0.98f, 1}, 1);
    } else {
        // Compact high-visibility racing telemetry HUD (elevated above trail sightline)
        if (game.race.phase != RacePhase::Finished) {
            Mat4 hud = panelAt(0, 0.72f, -2.35f, 0.05f);
            float hudBottom = (game.bike.handControlActive || game.bike.eyeTrackingActive) ? -0.285f : -0.22f;
            addUiQuad(whiteTex_, hud, -0.96f, hudBottom, 0.96f, 0.19f, 0, 0, 1, 1,
                      {0.012f, 0.018f, 0.022f, 0.72f});
            addUiQuad(whiteTex_, hud, -0.96f, 0.18f, 0.96f, 0.195f, 0, 0, 1, 1,
                      {1.0f, 0.46f, 0.08f, 0.95f});
            addUiText(hud, "TIME", -0.86f, 0.125f, 0.036f, {0.76f, 0.82f, 0.86f, 1}, 0);
            addUiText(hud, fmtClock(game.race.elapsed), -0.86f, 0.035f, 0.092f,
                      {1.0f, 1.0f, 1.0f, 1}, 0);

            // Upcoming feature warning in center of HUD
            const char* feat = game.upcomingFeatureName();
            if (game.race.phase == RacePhase::Racing && feat[0] != '\0') {
                char fbuf[48];
                snprintf(fbuf, sizeof(fbuf), "%s  %dM", feat, (int)std::round(game.race.upcomingDist));
                Vec4 fcol = (game.race.upcomingFeature & (TRK_JUMP | TRK_LIP))
                                ? Vec4{1.0f, 0.74f, 0.18f, 1.0f}
                                : Vec4{1.0f, 0.44f, 0.22f, 1.0f};
                addUiText(hud, fbuf, 0.0f, 0.055f, 0.052f, fcol, 1);
            }

            addUiText(hud, "SPEED", 0.36f, 0.125f, 0.036f, {0.76f, 0.82f, 0.86f, 1}, 0);
            char spd[32];
            snprintf(spd, sizeof(spd), "%d", (int)std::round(game.getSpeedKmh()));
            Vec4 spdCol = game.bike.boostTimer > 0.0f
                              ? Vec4{0.35f, 0.96f, 1.0f, 1.0f}
                              : Vec4{1.0f, 0.92f, 0.78f, 1.0f};
            addUiText(hud, spd, 0.68f, 0.035f, 0.096f, spdCol, 2);
            addUiText(hud, "KM/H", 0.90f, 0.035f, 0.036f, {0.76f, 0.82f, 0.86f, 1}, 2);

            // Course progress bar + checkpoint markers
            addUiQuad(whiteTex_, hud, -0.86f, -0.092f, 0.86f, -0.068f, 0, 0, 1, 1,
                      {0.16f, 0.18f, 0.19f, 0.95f});
            float prog = game.getProgress();
            addUiQuad(whiteTex_, hud, -0.86f, -0.092f, -0.86f + 1.72f * prog, -0.068f,
                      0, 0, 1, 1, {1.0f, 0.44f, 0.08f, 1});
            char distBuf[24];
            snprintf(distBuf, sizeof(distBuf), "%dM LEFT", (int)std::max(0.0f, game.stageEndS() - game.bike.s));
            addUiText(hud, distBuf, 0.86f, -0.042f, 0.028f, {0.72f, 0.88f, 0.96f, 1}, 2);
            for (float cp : game.track.checkpoints) {
                float cpProg = clampf((cp - game.track.startS) /
                                      std::max(1.0f, game.track.finishS - game.track.startS), 0, 1);
                float xx = -0.86f + 1.72f * cpProg;
                addUiQuad(whiteTex_, hud, xx - 0.006f, -0.106f, xx + 0.006f, -0.056f,
                          0, 0, 1, 1, {0.96f, 0.96f, 0.96f, 0.95f});
            }

            // Flow / Sprint Boost bar
            addUiText(hud, game.bike.boostTimer > 0.0f ? "BOOST" : "FLOW",
                      -0.86f, -0.158f, 0.038f,
                      game.bike.adrenaline >= 0.25f ? Vec4{0.35f, 0.94f, 1.0f, 1}
                                                    : Vec4{0.68f, 0.74f, 0.78f, 1}, 0);
            addUiQuad(whiteTex_, hud, -0.58f, -0.175f, 0.86f, -0.142f, 0, 0, 1, 1,
                      {0.12f, 0.16f, 0.18f, 0.92f});
            float flowFill = game.bike.boostTimer > 0.0f
                                 ? clampf(game.bike.boostTimer / 2.6f, 0.0f, 1.0f)
                                 : clampf(game.bike.adrenaline, 0.0f, 1.0f);
            Vec4 flowCol = game.bike.boostTimer > 0.0f
                               ? Vec4{1.0f, 0.85f, 0.22f, 1.0f}
                               : (game.bike.adrenaline >= 0.25f
                                      ? Vec4{0.18f, 0.86f, 0.98f, 1.0f}
                                      : Vec4{0.35f, 0.55f, 0.65f, 0.9f});
            addUiQuad(whiteTex_, hud, -0.58f, -0.172f, -0.58f + 1.44f * flowFill, -0.145f,
                      0, 0, 1, 1, flowCol);

            // Live Hand Tracking & Eye Gaze indicator strip
            if (game.bike.handControlActive || game.bike.eyeTrackingActive) {
                const char* postureLabel = "HANDS NEUTRAL";
                Vec4 postureCol{0.78f, 0.84f, 0.88f, 0.95f};
                if (!game.bike.handControlActive) {
                    postureLabel = "EYE GAZE ASSIST";
                    postureCol = {0.42f, 0.92f, 1.0f, 0.95f};
                } else if (game.bike.boostTimer > 0.0f) {
                    postureLabel = "AERO BOOST";
                    postureCol = {1.0f, 0.85f, 0.22f, 1.0f};
                } else if (game.bike.handPostureVis > 0.20f) {
                    postureLabel = "RAISE ACCEL";
                    postureCol = {0.26f, 0.95f, 0.62f, 1.0f};
                } else if (game.bike.handPostureVis < -0.20f) {
                    postureLabel = "LOWER BRAKE";
                    postureCol = {1.0f, 0.36f, 0.18f, 1.0f};
                }
                addUiText(hud, postureLabel, -0.86f, -0.242f, 0.036f, postureCol, 0);

                // Steering track bar with live center-tick and steering dot
                addUiQuad(whiteTex_, hud, -0.18f, -0.245f, 0.54f, -0.222f, 0, 0, 1, 1,
                          {0.14f, 0.18f, 0.21f, 0.92f});
                addUiQuad(whiteTex_, hud, 0.176f, -0.254f, 0.184f, -0.213f, 0, 0, 1, 1,
                          {0.55f, 0.62f, 0.66f, 0.85f});
                float dotX = 0.18f + clampf(game.bike.handSteerVis, -1.0f, 1.0f) * 0.34f;
                addUiQuad(whiteTex_, hud, dotX - 0.024f, -0.252f, dotX + 0.024f, -0.215f,
                          0, 0, 1, 1, {0.30f, 0.94f, 1.0f, 1.0f});

                if (game.race.flowCombo > 1) {
                    char cb[24];
                    snprintf(cb, sizeof(cb), "FLOW x%d", game.race.flowCombo);
                    addUiText(hud, cb, 0.86f, -0.242f, 0.038f, {1.0f, 0.82f, 0.22f, 1.0f}, 2);
                } else if (game.bike.eyeTrackingActive) {
                    addUiText(hud, "EYE ON", 0.86f, -0.242f, 0.034f,
                              {0.38f, 0.92f, 1.0f, 0.95f}, 2);
                }
            }

            // Live checkpoint split + delta popup
            if (game.race.splitPopup > 0 && game.race.lastCp >= 0) {
                char buf[64];
                snprintf(buf, sizeof(buf), "CP %d   %s", game.race.lastCp + 1,
                         fmtClock(game.race.split[game.race.lastCp]).c_str());
                float a = clampf(game.race.splitPopup, 0, 1);
                Mat4 sp = panelAt(0.56f, 0.06f, -1.75f, 0.02f);
                addUiText(sp, buf, 0, 0.03f, 0.058f, {1.0f, 0.62f, 0.16f, a}, 1);
                if (game.race.hasSplitDelta) {
                    char dbuf[32];
                    snprintf(dbuf, sizeof(dbuf), "%+.2fS", game.race.splitDelta);
                    Vec4 dcol = game.race.splitDelta <= 0.0f
                                    ? Vec4{0.25f, 1.0f, 0.42f, a}
                                    : Vec4{1.0f, 0.30f, 0.22f, a};
                    addUiText(sp, dbuf, 0, -0.045f, 0.062f, dcol, 1);
                }
            }

            // Dynamic action callout (Clean Landing / Near Miss / Sprint Boost)
            if (game.race.calloutTimer > 0 && !game.race.calloutText.empty()) {
                float a = clampf(game.race.calloutTimer, 0.0f, 1.0f);
                Mat4 cp = panelAt(0.0f, 0.18f, -1.68f, 0.02f);
                Vec4 col = game.race.calloutColor;
                col.w *= a;
                addUiText(cp, game.race.calloutText, 0, 0, 0.058f, col, 1);
            }

            // Soft off-track warning
            if (game.race.phase == RacePhase::Racing && game.bike.offTrackWarn > 0.35f) {
                Mat4 wp = panelAt(0.0f, -0.14f, -1.55f, 0.0f);
                addUiText(wp, "STAY ON TRAIL", 0, 0, 0.068f,
                          {1.0f, 0.26f, 0.14f, clampf(game.bike.offTrackWarn, 0.4f, 1.0f)}, 1);
            }
        }

        if (game.race.phase == RacePhase::Countdown) {
            Mat4 p = panelAt(0, 0.02f, -1.6f, 0.0f);
            addUiQuad(whiteTex_, p, -0.28f, -0.2f, 0.28f, 0.2f, 0, 0, 1, 1,
                      {0.02f, 0.03f, 0.03f, 0.48f});
            int n = (int)std::ceil(game.race.countdown);
            std::string s = n > 0 ? std::to_string(n) : "GO!";
            Vec4 c = n > 0 ? Vec4{1.0f, 0.48f, 0.08f, 1} : Vec4{0.30f, 1.0f, 0.42f, 1};
            addUiText(p, s, 0, 0, 0.34f, c, 1);
        }

        if (game.race.phase == RacePhase::Paused) {
            Mat4 p = panelAt(0, 0.0f, -1.50f, 0.0f);
            addUiQuad(panelTex_, p, -0.85f, -0.51f, 0.85f, 0.51f, 0, 0, 1, 1, {1, 1, 1, 0.96f});
            addUiText(p, "PAUSED", 0, 0.24f, 0.12f, {1.0f, 0.62f, 0.16f, 1}, 1);
            addUiText(p, "PINCH / A / TRIGGER   RESUME", 0, 0.04f, 0.050f, {0.95f, 0.96f, 0.98f, 1}, 1);
            addUiText(p, "HANDS LEFT / B   RESTART RUN", 0, -0.10f, 0.048f, {0.82f, 0.88f, 0.92f, 1}, 1);
            addUiText(p, "HANDS RIGHT / MENU   MAIN MENU", 0, -0.24f, 0.046f, {0.68f, 0.72f, 0.76f, 1}, 1);
        }

        if (game.race.phase == RacePhase::Crashed) {
            Mat4 p = panelAt(0, 0.0f, -1.35f, 0.0f);
            addUiQuad(whiteTex_, p, -0.54f, -0.22f, 0.54f, 0.22f, 0, 0, 1, 1,
                      {0.14f, 0.012f, 0.012f, 0.72f});
            addUiText(p, "CRASH", 0, 0.04f, 0.16f, {1.0f, 0.25f, 0.12f, 1}, 1);
            addUiText(p, "RESPAWNING AT CHECKPOINT", 0, -0.10f, 0.042f,
                      {0.95f, 0.85f, 0.8f, 1}, 1);
        }

        if (game.race.phase == RacePhase::Finished) {
            Mat4 p = panelAt(0, 0.04f, -2.05f, 0.0f);
            addUiQuad(panelTex_, p, -1.36f, -0.88f, 1.36f, 0.88f, 0, 0, 1, 1, {1, 1, 1, 1});
            addUiImage(p, logoTex_, -0.38f, 0.48f, 0.76f, 0.34f);

            char hdr[64];
            snprintf(hdr, sizeof(hdr), "%s   |   RANK %c",
                     game.race.newBest ? "NEW PERSONAL BEST!" : "FINISH!",
                     game.race.runRank);
            addUiText(p, hdr, 0, 0.37f, 0.082f,
                      game.race.newBest ? Vec4{0.32f, 1.0f, 0.48f, 1}
                                        : Vec4{1.0f, 0.68f, 0.16f, 1}, 1);
            addUiText(p, game.stageName(), 0, 0.27f, 0.042f, {0.58f, 0.88f, 0.98f, 1}, 1);

            // Score breakdown box
            addUiQuad(whiteTex_, p, -1.14f, -0.34f, 1.14f, 0.21f, 0, 0, 1, 1, {0.02f, 0.04f, 0.07f, 0.82f});
            char r1[64], r2[64], r3[64], r4[64];
            snprintf(r1, sizeof(r1), "TIME %s  (%s)", fmtClock(game.race.finishTime).c_str(), game.medalName());
            addUiText(p, r1, -1.04f, 0.14f, 0.046f, {0.95f, 0.96f, 0.98f, 1}, 0);
            snprintf(r1, sizeof(r1), "+%d PTS", game.race.runTimePts);
            addUiText(p, r1, 1.04f, 0.14f, 0.046f, {0.42f, 0.96f, 0.62f, 1}, 2);

            addUiText(p, "STAGE COMPLETION", -1.04f, 0.04f, 0.046f, {0.82f, 0.88f, 0.92f, 1}, 0);
            snprintf(r2, sizeof(r2), "+%d PTS", game.race.runBasePts);
            addUiText(p, r2, 1.04f, 0.04f, 0.046f, {0.42f, 0.96f, 0.62f, 1}, 2);

            snprintf(r3, sizeof(r3), "STYLE (TOP %d KM/H  CLEAN %d  NEAR %d)",
                     (int)std::round(game.race.maxSpeedKmh), game.race.cleanLandings, game.race.nearMissCount);
            addUiText(p, r3, -1.04f, -0.06f, 0.042f, {0.82f, 0.88f, 0.92f, 1}, 0);
            snprintf(r3, sizeof(r3), "+%d PTS", game.race.runStylePts);
            addUiText(p, r3, 1.04f, -0.06f, 0.046f, {0.42f, 0.96f, 0.62f, 1}, 2);

            snprintf(r4, sizeof(r4), "NO-CRASH BONUS (CRASHES: %d)", game.race.crashCount);
            addUiText(p, r4, -1.04f, -0.16f, 0.044f, {0.82f, 0.88f, 0.92f, 1}, 0);
            snprintf(r4, sizeof(r4), "+%d PTS", game.race.runCleanPts);
            addUiText(p, r4, 1.04f, -0.16f, 0.046f,
                     game.race.runCleanPts > 0 ? Vec4{0.42f, 0.96f, 0.62f, 1} : Vec4{0.62f, 0.66f, 0.70f, 1}, 2);

            addUiQuad(whiteTex_, p, -1.06f, -0.22f, 1.06f, -0.215f, 0, 0, 1, 1, {0.45f, 0.60f, 0.72f, 0.55f});

            char totL[64], totR[64];
            snprintf(totL, sizeof(totL), "RUN TOTAL   +%d PTS", game.race.runTotalPts);
            snprintf(totR, sizeof(totR), "CAREER   %d PTS", game.race.careerPoints);
            addUiText(p, totL, -1.04f, -0.29f, 0.056f, {1.0f, 0.84f, 0.22f, 1}, 0);
            addUiText(p, totR, 1.04f, -0.29f, 0.052f, {0.32f, 0.94f, 1.0f, 1}, 2);

            if (!game.race.justUnlockedText.empty()) {
                addUiQuad(whiteTex_, p, -1.08f, -0.52f, 1.08f, -0.39f, 0, 0, 1, 1, {0.06f, 0.28f, 0.22f, 0.92f});
                addUiText(p, game.race.justUnlockedText, 0, -0.455f, 0.052f, {0.38f, 1.0f, 0.68f, 1}, 1);
            } else {
                int nxt = game.nextUnlockPoints();
                if (nxt > 0) {
                    char nb[64];
                    snprintf(nb, sizeof(nb), "NEXT UNLOCK AT %d PTS  (%d PTS TO GO)",
                             nxt, std::max(0, nxt - game.race.careerPoints));
                    addUiText(p, nb, 0, -0.455f, 0.044f, {0.78f, 0.86f, 0.94f, 1}, 1);
                } else {
                    addUiText(p, "ALL STAGES & BIKES UNLOCKED!", 0, -0.455f, 0.046f, {0.42f, 1.0f, 0.68f, 1}, 1);
                }
            }

            addUiText(p, "BEST  " + fmtTime(game.currentBestTime()), 0, -0.58f, 0.044f,
                      {0.75f, 0.80f, 0.84f, 1}, 1);
            addUiText(p, "PINCH / A: RIDE AGAIN   |   HANDS L/R / B: MENU", 0, -0.71f, 0.048f,
                      {1.0f, 0.56f, 0.16f, 1}, 1);
        }
    }

    if (!uiVerts_.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER, uiVbo_);
        if (uiVerts_.size() > uiVboCap_) {
            uiVboCap_ = std::max(uiVerts_.size(), size_t(4096));
            glBufferData(GL_ARRAY_BUFFER, uiVboCap_ * sizeof(UiVertex), nullptr, GL_DYNAMIC_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, uiVerts_.size() * sizeof(UiVertex), uiVerts_.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

float Renderer::textWidth(const std::string& text, float size) const {
    return text.size() * size * 0.62f;
}

void Renderer::addUiQuad(GLuint tex, const Mat4& panel, float x0, float y0, float x1, float y1,
                         float u0, float v0, float u1, float v1, const Vec4& color) {
    if (uiBatches_.empty() || uiBatches_.back().tex != tex) {
        UiBatch b;
        b.tex = tex;
        b.start = (int)uiVerts_.size();
        b.count = 0;
        uiBatches_.push_back(b);
    }
    Vec3 p0 = panel.transformPoint({x0, y0, 0.001f});
    Vec3 p1 = panel.transformPoint({x1, y0, 0.001f});
    Vec3 p2 = panel.transformPoint({x1, y1, 0.001f});
    Vec3 p3 = panel.transformPoint({x0, y1, 0.001f});
    UiVertex v[6] = {
        {p0.x, p0.y, p0.z, u0, v0, color.x, color.y, color.z, color.w},
        {p1.x, p1.y, p1.z, u1, v0, color.x, color.y, color.z, color.w},
        {p2.x, p2.y, p2.z, u1, v1, color.x, color.y, color.z, color.w},
        {p0.x, p0.y, p0.z, u0, v0, color.x, color.y, color.z, color.w},
        {p2.x, p2.y, p2.z, u1, v1, color.x, color.y, color.z, color.w},
        {p3.x, p3.y, p3.z, u0, v1, color.x, color.y, color.z, color.w},
    };
    uiVerts_.insert(uiVerts_.end(), std::begin(v), std::end(v));
    uiBatches_.back().count += 6;
}

void Renderer::addUiImage(const Mat4& panel, GLuint tex, float x, float y, float w, float h) {
    addUiQuad(tex, panel, x, y, x + w, y + h, 0, 0, 1, 1, {1, 1, 1, 1});
}

void Renderer::addUiText(const Mat4& panel, const std::string& text, float x, float y,
                         float size, const Vec4& color, int align) {
    float total = textWidth(text, size);
    float start = x;
    if (align == 1) start = x - total * 0.5f;
    else if (align == 2) start = x - total;
    float adv = size * 0.62f;
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < 32 || ch > 127) ch = '?';
        int idx = ch - 32;
        int col = idx % 16;
        int row = idx / 16;
        float u0 = (float)col / 16.0f + 0.0008f;
        float u1 = (float)(col + 1) / 16.0f - 0.0008f;
        float v0 = 1.0f - (float)(row + 1) / 6.0f + 0.0008f;
        float v1 = 1.0f - (float)row / 6.0f - 0.0008f;
        float gx = start + i * adv;
        addUiQuad(fontTex_, panel, gx, y - size * 0.5f, gx + adv, y + size * 0.5f,
                  u0, v0, u1, v1, color);
    }
}

void Renderer::setMaterial(const Material& mat, const Vec3& camPos) {
    (void)camPos;
    glUniform4f(loc(progLit_ == 0 ? 0 : 0, "uBaseColor"), 0, 0, 0, 0);  // no-op placeholder
}

void Renderer::bindMaterialTex(const Material& mat) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mat.tex ? mat.tex : whiteTex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, mat.normalTex ? mat.normalTex : whiteTex_);
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::drawParts(const GpuMesh& mesh, const Mat4& model,
                         const std::vector<GLuint>& overrideVaos, bool instanced, int instanceCount) {
    (void)mesh; (void)model; (void)overrideVaos; (void)instanced; (void)instanceCount;
}

void Renderer::renderShadowMap(const Game& game) {
    if (!shadowFbo_ || !shadowTex_) return;
    Vec3 center = game.bike.eyeWorld;
    if (track_) center += track_->sample(game.bike.s).tan * 14.0f;
    center.y -= 2.0f;
    Vec3 eye = center + sunDir_ * 64.0f;
    Mat4 lv = lookAt(eye, center, {0, 1, 0});
    Mat4 lp = ortho(-24, 24, -24, 24, 1.0f, 128.0f);
    lightVP_ = lp * lv;
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glViewport(0, 0, shadowSize_, shadowSize_);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.8f, 4.0f);
    int pc = track_ ? (int)(game.bike.s / track_->chunkSize) : 0;
    glUseProgram(progDepthInst_);
    glUniformMatrix4fv(loc(progDepthInst_, "uLightVP"), 1, GL_FALSE, lightVP_.m);
    for (auto& g : groups_) {
        if (g.chunk == -999 || std::abs(g.chunk - pc) > 2) continue;
        if (g.mesh < 0 || g.mesh >= (int)world_.meshes.size()) continue;
        const auto& mesh = world_.meshes[g.mesh];
        for (size_t pi = 0; pi < mesh.parts.size(); ++pi) {
            const auto& part = mesh.parts[pi];
            if (part.material >= 0 && part.material < (int)worldMatCache_.size() &&
                !worldMatCache_[part.material].castsShadow) continue;
            glBindVertexArray(g.vaos[pi]);
            glDrawElementsInstanced(GL_TRIANGLES, part.indexCount, GL_UNSIGNED_INT, nullptr, g.count);
        }
    }
    glUseProgram(progDepth_);
    glUniformMatrix4fv(loc(progDepth_, "uLightVP"), 1, GL_FALSE, lightVP_.m);
    for (size_t ni = 0; ni < bike_.nodes.size(); ++ni) {
        const Node& n = bike_.nodes[ni];
        if (n.mesh < 0 || n.mesh >= (int)bike_.meshes.size()) continue;
        Mat4 model = game.bike.bikeRoot * bWorld_[ni];
        glUniformMatrix4fv(loc(progDepth_, "uModel"), 1, GL_FALSE, model.m);
        for (auto& part : bike_.meshes[n.mesh].parts) {
            if (part.material >= 0 && part.material < (int)bikeMatCache_.size() &&
                !bikeMatCache_[part.material].castsShadow) continue;
            glBindVertexArray(part.vao);
            glDrawElements(GL_TRIANGLES, part.indexCount, GL_UNSIGNED_INT, nullptr);
        }
    }
    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    static bool slogged = false;
    if (!slogged) { slogged = true; LOGI("shadow pass err 0x%x", glGetError()); }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::drawSky(const Mat4& invViewProj, const Vec3& camPos) {
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUseProgram(progSky_);
    Mat4 inv = invViewProj;
    glUniformMatrix4fv(loc(progSky_, "uInvViewProj"), 1, GL_FALSE, inv.m);
    glUniform3f(loc(progSky_, "uCamPos"), camPos.x, camPos.y, camPos.z);
    glUniform3f(loc(progSky_, "uFogColor"), fogColor_.x, fogColor_.y, fogColor_.z);
    glUniform1i(loc(progSky_, "uSkyMode"), skyMode_);
    glUniform1f(loc(progSky_, "uTime"), skyTime_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, skyTex_);
    glUniform1i(loc(progSky_, "uSky"), 0);
    glBindVertexArray(skyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
}

void Renderer::drawWorld(const Mat4& viewProj, const Vec3& camPos, const TrackData& track,
                         int playerChunk) {
    (void)track;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);

    glUseProgram(progLitInst_);
    glUniformMatrix4fv(loc(progLitInst_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform3f(loc(progLitInst_, "uSunDir"), sunDir_.x, sunDir_.y, sunDir_.z);
    glUniform3f(loc(progLitInst_, "uSunColor"), sunColor_.x, sunColor_.y, sunColor_.z);
    glUniform3f(loc(progLitInst_, "uAmbSky"), 0.46f, 0.54f, 0.64f);
    glUniform3f(loc(progLitInst_, "uAmbGround"), 0.22f, 0.20f, 0.17f);
    glUniform3f(loc(progLitInst_, "uFogColor"), fogColor_.x, fogColor_.y, fogColor_.z);
    glUniform1f(loc(progLitInst_, "uFogDensity"), 0.0011f);
    glUniform3f(loc(progLitInst_, "uCamPos"), camPos.x, camPos.y, camPos.z);
    glUniform3f(loc(progLitInst_, "uHeadlightPos"), headlightPos_.x, headlightPos_.y, headlightPos_.z);
    glUniform3f(loc(progLitInst_, "uHeadlightDir"), headlightDir_.x, headlightDir_.y, headlightDir_.z);
    glUniform1f(loc(progLitInst_, "uHeadlightOn"), headlightOn_);
    glUniform1i(loc(progLitInst_, "uTex"), 0);
    glUniform1i(loc(progLitInst_, "uNormalTex"), 1);
    glUniform1i(loc(progLitInst_, "uShadowMap"), 2);
    glUniformMatrix4fv(loc(progLitInst_, "uLightVP"), 1, GL_FALSE, lightVP_.m);
    glUniform1f(loc(progLitInst_, "uShadowEnabled"), shadowTex_ ? 1.0f : 0.0f);
    glUniform1f(loc(progLitInst_, "uShadowDebug"), 0.0f);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);

    auto setCommonMat = [&](GLuint prog, const Material& m, const MatCache& mc) {
        glUniform4f(loc(prog, "uBaseColor"), m.baseColor.x * mc.bright, m.baseColor.y * mc.bright,
                    m.baseColor.z * mc.bright, m.baseColor.w);
        glUniform1f(loc(prog, "uRoughness"), m.roughness);
        glUniform1f(loc(prog, "uMetallic"), m.metallic);
        glUniform1f(loc(prog, "uAlphaClip"), m.alphaClip ? 1.0f : 0.0f);
        glUniform1f(loc(prog, "uHasNormal"), m.normalTex ? 1.0f : 0.0f);
        glUniform1f(loc(prog, "uEmissive"), m.emissive ? 0.22f : 0.0f);
        glUniform1f(loc(prog, "uDetail"), mc.detail);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m.tex ? m.tex : whiteTex_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m.normalTex ? m.normalTex : whiteTex_);
        glActiveTexture(GL_TEXTURE0);
        if (m.doubleSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
    };

    FrustumPlanes frustum = FrustumPlanes::fromViewProj(viewProj);
    const Material kDefaultMat{};
    const MatCache kDefaultCache{};
    int drawnGroups = 0, drawnInstances = 0;
    for (auto& g : groups_) {
        if (g.chunk != -999 && (g.chunk < playerChunk - 2 || g.chunk > playerChunk + 5)) continue;
        if (g.chunk != -999 && !frustum.visible(g.bounds)) continue;
        drawnGroups++;
        drawnInstances += g.count;
        if (g.mesh < 0 || g.mesh >= (int)world_.meshes.size()) continue;
        const auto& mesh = world_.meshes[g.mesh];
        for (size_t pi = 0; pi < mesh.parts.size(); ++pi) {
            const auto& part = mesh.parts[pi];
            bool validMat = (part.material >= 0 && part.material < (int)world_.materials.size());
            const Material& m = validMat ? world_.materials[part.material] : kDefaultMat;
            const MatCache& mc = validMat ? worldMatCache_[part.material] : kDefaultCache;
            setCommonMat(progLitInst_, m, mc);
            glBindVertexArray(g.vaos[pi]);
            glDrawElementsInstanced(GL_TRIANGLES, part.indexCount, GL_UNSIGNED_INT, nullptr, g.count);
        }
    }
    glBindVertexArray(0);
    static int logFrame = 0;
    if ((logFrame++ % 240) == 0) {
        LOGI("drawWorld cam %.1f %.1f %.1f chunk %d groups %d/%zu instances %d",
             camPos.x, camPos.y, camPos.z, playerChunk, drawnGroups, groups_.size(), drawnInstances);
    }

    glUseProgram(progLit_);
    glUniformMatrix4fv(loc(progLit_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform3f(loc(progLit_, "uSunDir"), sunDir_.x, sunDir_.y, sunDir_.z);
    glUniform3f(loc(progLit_, "uSunColor"), sunColor_.x, sunColor_.y, sunColor_.z);
    glUniform3f(loc(progLit_, "uAmbSky"), 0.46f, 0.54f, 0.64f);
    glUniform3f(loc(progLit_, "uAmbGround"), 0.22f, 0.20f, 0.17f);
    glUniform3f(loc(progLit_, "uFogColor"), fogColor_.x, fogColor_.y, fogColor_.z);
    glUniform1f(loc(progLit_, "uFogDensity"), 0.0011f);
    glUniform3f(loc(progLit_, "uCamPos"), camPos.x, camPos.y, camPos.z);
    glUniform3f(loc(progLit_, "uHeadlightPos"), headlightPos_.x, headlightPos_.y, headlightPos_.z);
    glUniform3f(loc(progLit_, "uHeadlightDir"), headlightDir_.x, headlightDir_.y, headlightDir_.z);
    glUniform1f(loc(progLit_, "uHeadlightOn"), headlightOn_);
    glUniform1i(loc(progLit_, "uTex"), 0);
    glUniform1i(loc(progLit_, "uNormalTex"), 1);
    glUniform1i(loc(progLit_, "uShadowMap"), 2);
    glUniformMatrix4fv(loc(progLit_, "uLightVP"), 1, GL_FALSE, lightVP_.m);
    glUniform1f(loc(progLit_, "uShadowEnabled"), shadowTex_ ? 1.0f : 0.0f);
    glUniform1f(loc(progLit_, "uShadowDebug"), 0.0f);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);

    for (int ni : dynamicMeshNodes_) {
        const Node& n = world_.nodes[ni];
        const auto& mesh = world_.meshes[n.mesh];
        const Mat4& model = wWorld_[ni];
        glUniformMatrix4fv(loc(progLit_, "uModel"), 1, GL_FALSE, model.m);
        for (auto& part : mesh.parts) {
            bool validMat = (part.material >= 0 && part.material < (int)world_.materials.size());
            const Material& m = validMat ? world_.materials[part.material] : kDefaultMat;
            const MatCache& mc = validMat ? worldMatCache_[part.material] : kDefaultCache;
            setCommonMat(progLit_, m, mc);
            glBindVertexArray(part.vao);
            glDrawElements(GL_TRIANGLES, part.indexCount, GL_UNSIGNED_INT, nullptr);
        }
    }
    glEnable(GL_CULL_FACE);
}

void Renderer::drawBike(const Mat4& viewProj, const Vec3& camPos, const Mat4& bikeRoot, int bikeIndex) {
    glUseProgram(progLit_);
    glUniformMatrix4fv(loc(progLit_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform3f(loc(progLit_, "uSunDir"), sunDir_.x, sunDir_.y, sunDir_.z);
    glUniform3f(loc(progLit_, "uSunColor"), sunColor_.x, sunColor_.y, sunColor_.z);
    glUniform3f(loc(progLit_, "uAmbSky"), 0.64f, 0.70f, 0.76f);
    glUniform3f(loc(progLit_, "uAmbGround"), 0.22f, 0.20f, 0.17f);
    glUniform3f(loc(progLit_, "uFogColor"), fogColor_.x, fogColor_.y, fogColor_.z);
    glUniform1f(loc(progLit_, "uFogDensity"), 0.0011f);
    glUniform3f(loc(progLit_, "uCamPos"), camPos.x, camPos.y, camPos.z);
    glUniform3f(loc(progLit_, "uHeadlightPos"), headlightPos_.x, headlightPos_.y, headlightPos_.z);
    glUniform3f(loc(progLit_, "uHeadlightDir"), headlightDir_.x, headlightDir_.y, headlightDir_.z);
    glUniform1f(loc(progLit_, "uHeadlightOn"), headlightOn_);
    glUniform1i(loc(progLit_, "uTex"), 0);
    glUniform1i(loc(progLit_, "uNormalTex"), 1);
    glUniform1i(loc(progLit_, "uShadowMap"), 2);
    glUniformMatrix4fv(loc(progLit_, "uLightVP"), 1, GL_FALSE, lightVP_.m);
    glUniform1f(loc(progLit_, "uShadowEnabled"), shadowTex_ ? 1.0f : 0.0f);
    glUniform1f(loc(progLit_, "uShadowDebug"), 0.0f);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    for (size_t ni = 0; ni < bike_.nodes.size(); ++ni) {
        const Node& n = bike_.nodes[ni];
        if (n.mesh < 0 || n.mesh >= (int)bike_.meshes.size()) continue;
        Mat4 model = bikeRoot * bWorld_[ni];
        glUniformMatrix4fv(loc(progLit_, "uModel"), 1, GL_FALSE, model.m);
        for (auto& part : bike_.meshes[n.mesh].parts) {
            const Material& m = (part.material >= 0 && part.material < (int)bike_.materials.size())
                                    ? bike_.materials[part.material] : Material{};
            Vec4 bc = m.baseColor;
            if (bikeIndex == 1) {
                if (m.name == "BikePaint") bc = {0.16f, 0.20f, 0.24f, 1.0f};
                else if (m.name == "BikeOrange") bc = {0.10f, 0.84f, 0.96f, 1.0f};
            } else if (bikeIndex == 2) {
                if (m.name == "BikePaint") bc = {0.92f, 0.94f, 0.96f, 1.0f};
                else if (m.name == "BikeOrange") bc = {0.95f, 0.72f, 0.16f, 1.0f};
            } else if (bikeIndex == 3) {
                if (m.name == "BikePaint") bc = {0.82f, 0.09f, 0.10f, 1.0f};
                else if (m.name == "BikeOrange") bc = {0.78f, 0.80f, 0.84f, 1.0f};
            } else if (bikeIndex == 4) {
                if (m.name == "BikePaint") bc = {0.88f, 0.94f, 0.98f, 1.0f};
                else if (m.name == "BikeOrange") bc = {0.14f, 0.46f, 0.96f, 1.0f};
            } else if (bikeIndex == 5) {
                if (m.name == "BikePaint") bc = {0.07f, 0.08f, 0.10f, 1.0f};
                else if (m.name == "BikeOrange") bc = {0.98f, 0.78f, 0.18f, 1.0f};
            }
            glUniform4f(loc(progLit_, "uBaseColor"), bc.x, bc.y, bc.z, bc.w);
            glUniform1f(loc(progLit_, "uRoughness"), m.roughness);
            glUniform1f(loc(progLit_, "uMetallic"), m.metallic);
            glUniform1f(loc(progLit_, "uAlphaClip"), m.alphaClip ? 1.0f : 0.0f);
            glUniform1f(loc(progLit_, "uHasNormal"), m.normalTex ? 1.0f : 0.0f);
            glUniform1f(loc(progLit_, "uEmissive"), m.emissive ? 0.22f : 0.0f);
            glUniform1f(loc(progLit_, "uDetail"), 0.0f);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m.tex ? m.tex : whiteTex_);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m.normalTex ? m.normalTex : whiteTex_);
            glActiveTexture(GL_TEXTURE0);
            if (m.doubleSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
            glBindVertexArray(part.vao);
            glDrawElements(GL_TRIANGLES, part.indexCount, GL_UNSIGNED_INT, nullptr);
        }
    }
    glBindVertexArray(0);
}

void Renderer::drawUi(const Mat4& viewProj) {
    if (uiVerts_.empty()) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progUi_);
    glUniformMatrix4fv(loc(progUi_, "uViewProj"), 1, GL_FALSE, viewProj.m);
    glUniform1i(loc(progUi_, "uTex"), 0);
    glBindVertexArray(uiVao_);
    for (auto& b : uiBatches_) {
        if (b.count <= 0) continue;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, b.tex ? b.tex : whiteTex_);
        glDrawArrays(GL_TRIANGLES, b.start, b.count);
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
}

void Renderer::drawOverlayTex(GLuint tex, float alpha, bool additive) {
    if (!tex) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progOverlay_);
    glUniform1f(loc(progOverlay_, "uAlpha"), alpha);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniform1i(loc(progOverlay_, "uTex"), 0);
    glBindVertexArray(overlayVao_);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
}

void Renderer::drawVignette(float alpha) {
    drawOverlayTex(vignetteTex_, alpha, false);
    float speed = clampf((alpha - 0.28f) / 0.30f, 0.0f, 1.0f);
    drawOverlayTex(speedTex_, speed * 0.10f, true);
}

void Renderer::renderEye(int eye, int width, int height, const XrView& view,
                         const Mat4& viewMat, const Mat4& projMat,
                         const Game& game, const Mat4& headWorld) {
    (void)eye;
    frameWidth_ = width;
    frameHeight_ = height;
    glViewport(0, 0, width, height);
    glClearColor(0.02f, 0.025f, 0.03f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    Mat4 viewProj = projMat * viewMat;
    Mat4 invViewProj = inverseMat(viewProj);
    Mat4 invView = inverseMat(viewMat);
    Vec3 camPos{invView.at(0, 3), invView.at(1, 3), invView.at(2, 3)};
    drawSky(invViewProj, camPos);
    int playerChunk = track_ ? (int)(game.bike.s / track_->chunkSize) : 0;
    static int camLog = 0;
    if ((camLog++ % 120) == 0) {
        Mat4 cam = viewMat.inverseRigid();
        Vec3 fwd = cam.transformDir({0, 0, -1});
        Vec3 up = cam.transformDir({0, 1, 0});
        auto tp = track_ ? track_->sample(game.bike.s) : TrackSample{};
        Vec3 p{0, 200, -20};
        Vec4 cp{p.x, p.y, p.z, 1};
        Vec4 cl{viewProj.at(0,0)*cp.x+viewProj.at(0,1)*cp.y+viewProj.at(0,2)*cp.z+viewProj.at(0,3),
                viewProj.at(1,0)*cp.x+viewProj.at(1,1)*cp.y+viewProj.at(1,2)*cp.z+viewProj.at(1,3),
                viewProj.at(2,0)*cp.x+viewProj.at(2,1)*cp.y+viewProj.at(2,2)*cp.z+viewProj.at(2,3),
                viewProj.at(3,0)*cp.x+viewProj.at(3,1)*cp.y+viewProj.at(3,2)*cp.z+viewProj.at(3,3)};
        LOGI("CAM pos %.1f %.1f %.1f fwd %.2f %.2f %.2f up %.2f %.2f %.2f tan %.2f %.2f %.2f yaw %.1f proj %.2f %.2f %.2f w%.2f",
             camPos.x, camPos.y, camPos.z, fwd.x, fwd.y, fwd.z, up.x, up.y, up.z,
             tp.tan.x, tp.tan.y, tp.tan.z, std::atan2(-tp.tan.x, -tp.tan.z),
             cl.x, cl.y, cl.z, cl.w);
    }
    if (track_) drawWorld(viewProj, camPos, *track_, playerChunk);
    drawTireTracks(viewProj);
    drawBike(viewProj, camPos, game.bike.bikeRoot, game.race.bikeIndex);
    drawHands(viewProj, camPos, game);
    drawParticles(viewProj, viewMat);
    float comfScale = (game.race.comfortLevel == 0) ? 0.35f :
                      (game.race.comfortLevel == 2) ? 1.35f : 1.0f;
    float alpha = (0.18f + 0.38f * clampf(game.bike.speed / 22.0f, 0.0f, 1.0f)) * comfScale;
    alpha += game.bike.impactFlash * 0.35f;
    if (game.race.phase == RacePhase::Menu || game.race.phase == RacePhase::Countdown ||
        game.race.phase == RacePhase::Finished) alpha = 0.0f;
    if (game.race.phase == RacePhase::Crashed) alpha = 0.85f;
    if (game.race.phase == RacePhase::Paused) alpha = 0.55f;
    if (alpha > 0.001f) drawVignette(clampf(alpha, 0.0f, 0.92f));
    drawUi(viewProj);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}

void Renderer::debugSaveEye(const char* dir) {
    if (frameWidth_ <= 0 || frameHeight_ <= 0 || !dir) return;
    int w = frameWidth_;
    int h = frameHeight_;
    std::vector<unsigned char> px((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    std::string path = std::string(dir) + "/eye.ppm";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { LOGE("debugSaveEye fopen failed %s", path.c_str()); return; }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<unsigned char> row((size_t)w * 3);
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            row[x*3+0] = px[((size_t)y*w + x)*4 + 0];
            row[x*3+1] = px[((size_t)y*w + x)*4 + 1];
            row[x*3+2] = px[((size_t)y*w + x)*4 + 2];
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    LOGI("debug eye saved %s (%dx%d)", path.c_str(), w, h);
}

void Renderer::shutdown() {
    world_.shutdown();
    bike_.shutdown();
    for (auto& g : groups_) {
        if (g.instVbo) glDeleteBuffers(1, &g.instVbo);
        for (GLuint v : g.vaos) glDeleteVertexArrays(1, &v);
    }
    groups_.clear();
    if (shadowFbo_) glDeleteFramebuffers(1, &shadowFbo_);
    if (shadowTex_) glDeleteTextures(1, &shadowTex_);
    GLuint progs[] = {progLit_, progLitInst_, progSky_, progUi_, progOverlay_, progDebug_,
                      progDepth_, progDepthInst_, progParticle_};
    for (GLuint p : progs) if (p) glDeleteProgram(p);
    GLuint texes[] = {skyTex_, fontTex_, logoTex_, helpTex_, panelTex_, guideHudTex_, vignetteTex_, speedTex_, whiteTex_};
    for (GLuint t : particleTex_) if (t) glDeleteTextures(1, &t);
    for (GLuint t : texes) if (t) glDeleteTextures(1, &t);
    GLuint vaos[] = {skyVao_, overlayVao_, uiVao_, particleVao_};
    for (GLuint v : vaos) if (v) glDeleteVertexArrays(1, &v);
    GLuint vbos[] = {skyVbo_, overlayVbo_, uiVbo_, particleVbo_};
    for (GLuint v : vbos) if (v) glDeleteBuffers(1, &v);
}
