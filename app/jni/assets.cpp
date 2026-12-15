#include "assets.h"
#include <android/log.h>
#include <cstring>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BlackrockAssets", __VA_ARGS__)

std::vector<uint8_t> Assets::read(const char* path) const {
    std::vector<uint8_t> out;
    if (!mgr) return out;
    AAsset* asset = AAssetManager_open(mgr, path, AASSET_MODE_BUFFER);
    if (!asset) {
        LOGE("Asset missing: %s", path);
        return out;
    }
    off_t len = AAsset_getLength64(asset);
    out.resize((size_t)len);
    size_t readTotal = 0;
    while (readTotal < (size_t)len) {
        int r = AAsset_read(asset, out.data() + readTotal, (size_t)len - readTotal);
        if (r <= 0) break;
        readTotal += (size_t)r;
    }
    AAsset_close(asset);
    out.resize(readTotal);
    return out;
}

std::string Assets::readText(const char* path) const {
    auto data = read(path);
    return std::string((const char*)data.data(), data.size());
}
