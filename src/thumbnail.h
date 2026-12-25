#pragma once
#include "common.h"
#include <string>

struct MediaInfo {
    int width = 0;
    int height = 0;
    double duration = 0.0;
    double fps = 0.0;
    std::wstring codec;
};

bool makeThumbnail(const std::wstring& path, Thumbnail& out, MediaInfo* info = nullptr, std::wstring* error = nullptr);
