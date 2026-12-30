#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/RadiaProbeSettings.h>

// 화면 probe와 그 광선이 atlas에 놓이는 자리다(Docs/Design/Renderer 37.5m절 3). 셰이더 쪽은
// Radia/RadiaProbeCommon.rsh다.
//
// 사용 예:
//   const RadiaProbeLayout layout = MakeRadiaProbeLayout(settings, quality, view.renderSize);
//   const IntVec2 pixel = layout.JitterOf(frame, settings.fixedJitter);
namespace rocks::render {

// 순서 번호가 되풀이하는 길이다(RadiaProbeSequence — Radia/RadiaProbeCommon.rsh).
inline constexpr uint32 RadiaProbeSequenceLength = 8;

struct RadiaProbeLayout {
    // 타일 한 변의 픽셀 수(P)와 probe마다의 칸 수의 한 변(N)이다.
    uint32 tileSize = 0;
    uint32 rays = 0;
    // 타일 격자(W × H)와, 더 놓은 probe를 담는 줄 수다.
    uint32 width = 0;
    uint32 height = 0;
    uint32 extraRows = 0;
    // 놓을 수 있는 probe의 수다. 타일의 probe를 포함한다.
    uint32 maxProbes = 0;

    bool operator==(const RadiaProbeLayout&) const noexcept = default;

    bool IsEmpty() const noexcept {
        return width == 0 || height == 0;
    }

    uint32 TileCount() const noexcept {
        return width * height;
    }

    // probe마다 texel 하나, 칸마다 하나, 조도의 칸(테두리 포함)마다 하나인 텍스처의 크기다.
    ROCKS_RENDERER_API IntVec2 ProbeAtlasSize() const noexcept;
    ROCKS_RENDERER_API IntVec2 RayAtlasSize() const noexcept;
    ROCKS_RENDERER_API IntVec2 IrradianceAtlasSize() const noexcept;
    // 놓을 수 있는 모든 probe의 광선 수다.
    ROCKS_RENDERER_API uint64 MaxRays() const noexcept;

    // 순서 번호의 프레임에 타일의 probe가 보는 픽셀의 타일 안 자리다.
    // RadiaProbeSequenceLength마다 되풀이한다.
    ROCKS_RENDERER_API IntVec2 JitterOf(uint32 sequence) const noexcept;
};

// 품질(PostSettings::radiaFinalGatherQuality)과 화면 크기로 정한다. 칸 수는 √품질에 비례하고,
// 품질이 6 이상이면 타일이 절반이다. 광선 atlas가 텍스처의 상한을 넘으면 타일을 키운다.
// renderSize가 비었으면 빈 배치다.
ROCKS_RENDERER_API RadiaProbeLayout MakeRadiaProbeLayout(const RadiaProbeSettings& settings,
                                                         float quality,
                                                         IntVec2 renderSize) noexcept;

// 픽셀이 읽는 자리를 흔드는 폭(타일 대비)이다. 품질이 4 이상이면 절반이다.
ROCKS_RENDERER_API float RadiaGatherJitterWidth(float quality) noexcept;

// 시간 누적이 세는 프레임 수의 상한이다. 갱신 속도(PostSettings::
// radiaFinalGatherLightingUpdateSpeed)가 빠르면 줄어든다.
ROCKS_RENDERER_API float RadiaGatherFrameLimit(const RadiaProbeSettings& settings,
                                               float updateSpeed) noexcept;

// 이 프레임의 순서 번호다. fixedJitter가 음수가 아니면 늘 그 번호다.
ROCKS_RENDERER_API uint32 RadiaProbeSequenceOf(const RadiaProbeSettings& settings,
                                               uint64 frame) noexcept;

// 거친 반사의 빛에서 절반으로 줄인 격자의 비율(0–1)이다(37.5o절 4.1). 표본 넷이 나누어 맡는 넓이에
// 맞춘다. rays는 probe 한 변의 칸 수다.
ROCKS_RENDERER_API float RadiaProbeRoughBlend(uint32 rays) noexcept;

} // namespace rocks::render
