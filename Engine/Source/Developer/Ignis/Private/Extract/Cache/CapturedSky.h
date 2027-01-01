#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>

namespace rocks::bake_extract {

// CapturedScene 하늘의 cube 하나와 그 입력의 키다(SkyCaptureKey, BakeExtractCache).
struct CapturedSky {
    explicit CapturedSky(Allocator& allocator) noexcept : faces(allocator) {
    }

    CapturedSky(CapturedSky&&) noexcept = default;
    CapturedSky& operator=(CapturedSky&&) noexcept = default;

    ContentHash key{};
    Array<LinearColor> faces;
    // 버린 표본(IGN020)과 층이 넘친 광선(IGN022)의 수다.
    uint64 rejectedSamples = 0;
    uint64 overflowRays = 0;
};

} // namespace rocks::bake_extract
