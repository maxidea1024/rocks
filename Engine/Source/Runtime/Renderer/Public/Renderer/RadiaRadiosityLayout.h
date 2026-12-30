#pragma once

#include <Base/Types.h>
#include <Renderer/RadiaSettings.h>

// surface cache 간접광(radiosity)의 probe와 광선이 atlas에 놓이는
// 자리다(Docs/Design/Renderer 37.5k절 3). 셰이더 쪽은 Radia/RadiaRadiosityCommon.rsh다.
//
// 사용 예:
//   const RadiaRadiosityLayout layout = MakeRadiaRadiosityLayout(settings, 1.0f, atlasSize);
//   if (layout.IsEnabled()) {
//       const uint32 side = layout.RayAtlasSize(atlasSize);
//   }
namespace rocks::render {

struct RadiaRadiosityLayout {
    // probe 간격(texel)의 log2다(0–3).
    uint32 spacingShift = 0;
    // probe마다 반구를 이 수의 제곱으로 나눈다. 0이면 radiosity를 쓰지 않는다.
    uint32 resolution = 0;

    bool operator==(const RadiaRadiosityLayout&) const noexcept = default;

    bool IsEnabled() const noexcept {
        return resolution != 0;
    }

    // 타일(8 × 8 texel) 한 변의 probe 수와, 타일 하나의 모든 광선을 담는 정사각형 한 변의 칸 수다.
    ROCKS_RENDERER_API uint32 ProbesPerTileSide() const noexcept;
    ROCKS_RENDERER_API uint32 BlockSide() const noexcept;
    // 타일 하나의 광선을 thread 64개씩 나눈 묶음 수다.
    ROCKS_RENDERER_API uint32 GroupsPerTile() const noexcept;
    // probe atlas와 광선 atlas 한 변의 texel 수다.
    ROCKS_RENDERER_API uint32 ProbeAtlasSize(uint32 atlasSize) const noexcept;
    ROCKS_RENDERER_API uint32 RayAtlasSize(uint32 atlasSize) const noexcept;
};

// 간격을 2의 거듭제곱으로 올리고, 광선 atlas가 텍스처의 상한을 넘으면 반구 해상도를 줄인다. 끄면
// resolution이 0이다. quality(RadiaSceneQuality::lightingQuality)는 광선 수에 곱하고, 6 이상이면
// 간격도 절반이다. atlasSize는 surface cache atlas 한 변의 texel 수다.
ROCKS_RENDERER_API RadiaRadiosityLayout MakeRadiaRadiosityLayout(const RadiaSettings& settings,
                                                                 float quality,
                                                                 uint32 atlasSize) noexcept;

// 시간 누적에 셀 수 있는 수(1 이상, 이번을 포함한다)다. 새 값의 몫은 1 ÷ 센 수다. 누적을 끄면
// 1이다.
ROCKS_RENDERER_API uint32 RadiosityHistoryLimit(const RadiaRadiositySettings& settings) noexcept;

} // namespace rocks::render
