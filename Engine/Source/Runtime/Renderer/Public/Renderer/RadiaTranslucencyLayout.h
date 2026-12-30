#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Renderer/RadiaSettings.h>

// 간접광 볼륨의 격자와 자기 world probe의 설정이다(Docs/Design/Renderer 37.5p절 3·4). 셰이더 쪽은
// Radia/RadiaTranslucencyMath.rsh다.
//
// 사용 예:
//   const float end = RadiaTranslucencyEndDistanceOf(settings.translucency, maxTraceDistance);
//   const RadiaTranslucencyLayout layout =
//       MakeRadiaTranslucencyLayout(settings.translucency, end, view.renderSize);
//   ... layout.TextureSize() 크기의 볼륨 ...
namespace rocks::render {

struct RadiaTranslucencyLayout {
    // 격자의 폭과 높이, slice 수다.
    IntVec3 cells{0, 0, 0};
    // 칸 한 변의 픽셀 수다.
    uint32 pixelSize = 0;

    bool operator==(const RadiaTranslucencyLayout&) const noexcept = default;

    bool IsEmpty() const noexcept {
        return cells.x <= 0 || cells.y <= 0 || cells.z <= 0;
    }

    // slice를 가로로 잇고, 밝기와 밝기 × 방향을 위아래로 담은 텍스처다.
    IntVec2 TextureSize() const noexcept {
        return IntVec2{cells.x * cells.z, cells.y * 2};
    }
};

// view 깊이(cm)의 slice 좌표와, 그 반대다. 칸 z는 [z, z + 1)이다.
ROCKS_RENDERER_API float RadiaTranslucencySliceOfDepth(float viewDepth) noexcept;
ROCKS_RENDERER_API float RadiaTranslucencyDepthOfSlice(float slice) noexcept;

// 볼륨이 끝나는 view 깊이(1–100000 cm)다. maxTraceDistance는 광선의 최대 거리다.
ROCKS_RENDERER_API float RadiaTranslucencyEndDistanceOf(const RadiaTranslucencySettings& settings,
                                                        float maxTraceDistance) noexcept;

// 빈 view면 빈 배치다. 텍스처가 상한을 넘으면 칸을 키운다.
ROCKS_RENDERER_API RadiaTranslucencyLayout MakeRadiaTranslucencyLayout(
    const RadiaTranslucencySettings& settings, float endDistance, IntVec2 renderSize) noexcept;

// 이 볼륨의 world probe 설정이다. clipmap은 endDistance를 덮을 때까지 있다(6개까지).
ROCKS_RENDERER_API RadiaWorldProbeSettings RadiaTranslucencyProbesOf(const RadiaSettings& settings,
                                                                     float endDistance) noexcept;

// 이번 프레임에 추적하는 칸 안의 자리(0–1)다. 흔들지 않으면 가운데다.
ROCKS_RENDERER_API Vec3 RadiaTranslucencyJitterOf(const RadiaTranslucencySettings& settings,
                                                  uint64 frameNumber) noexcept;

} // namespace rocks::render
