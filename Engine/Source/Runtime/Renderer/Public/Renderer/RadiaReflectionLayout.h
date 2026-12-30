#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostRadiaSettings.h>
#include <Renderer/RadiaReflectionSettings.h>

// 추적하는 Radia 반사의 크기와 수다(Docs/Design/Renderer 37.5o절 3·5·6). 설정과 view의 품질에서
// 정한다.
//
// 사용 예:
//   const RadiaReflectionLayout layout =
//       MakeRadiaReflectionLayout(settings.reflection, view.post.radia, view.renderSize);
//   ... layout.traceSize 크기의 광선 텍스처, layout.TileCount()칸의 타일 목록 ...
namespace rocks::render {

// 타일 한 변의 픽셀 수다(Radia/RadiaReflectionCommon.rsh의 RADIA_REFLECTION_TILE).
inline constexpr uint32 RadiaReflectionTileSize = 8;

struct RadiaReflectionLayout {
    // 광선 하나의 한 변의 픽셀 수(1이나 2)와, 추적하는 해상도다.
    uint32 factor = 1;
    IntVec2 traceSize{0, 0};
    IntVec2 tiles{0, 0};
    // 추적하는 거칠기의 상한(0–1)이다.
    float maxRoughness = 0.0f;
    // 반사 광선이 튕기는 횟수(1 이상)다. 히트를 그 자리에서 비추는 반사만 쓴다(Docs/Design/RayScene
    // 8.4.7절).
    uint32 bounces = 1;
    // 이웃 모으기와 공간 필터의 표본 수와 가장 큰 반지름(픽셀)이다. 끄면 반지름이 0이다.
    uint32 gatherSamples = 0;
    float gatherRadius = 0.0f;
    uint32 filterSamples = 0;
    float filterRadius = 0.0f;

    bool operator==(const RadiaReflectionLayout&) const noexcept = default;

    bool IsEmpty() const noexcept {
        return tiles.x <= 0 || tiles.y <= 0;
    }

    uint32 TileCount() const noexcept {
        return static_cast<uint32>(tiles.x) * static_cast<uint32>(tiles.y);
    }

    uint32 RayCount() const noexcept {
        return static_cast<uint32>(traceSize.x) * static_cast<uint32>(traceSize.y);
    }
};

// 빈 view면 빈 배치다. 범위를 벗어난 값은 자른다.
ROCKS_RENDERER_API RadiaReflectionLayout
MakeRadiaReflectionLayout(const RadiaReflectionSettings& settings, const PostRadiaSettings& quality,
                          IntVec2 renderSize) noexcept;

} // namespace rocks::render
