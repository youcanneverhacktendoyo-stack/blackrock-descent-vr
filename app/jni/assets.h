#pragma once
#include <android/asset_manager.h>
#include <string>
#include <vector>
#include <cstdint>

struct Assets {
    AAssetManager* mgr = nullptr;
    std::vector<uint8_t> read(const char* path) const;
    std::string readText(const char* path) const;
};
