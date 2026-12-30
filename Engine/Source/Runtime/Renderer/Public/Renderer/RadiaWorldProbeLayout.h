#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Renderer/RadiaSettings.h>

// world probe의 격자와 atlas의 크기, view마다의 자리다(Docs/Design/Renderer 37.5n절 3·4). 셰이더
// 쪽은 Radia/RadiaWorldProbePlacement.rsh다.
//
// 사용 예:
//   const RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(settings, probeLayout.rays);
//   placement.Update(layout, view.cameraLocation);
//   if (placement.Resets()) { ... 지난 칸을 쓰지 않는다 ... }
//   const RadiaWorldProbeClipmap& first = placement.Clipmap(0);
namespace rocks::render {

// clipmap 수의 상한이다(Shared/RadiaWorldProbeLayout.h의 RadiaWorldProbeMaxClipmaps).
inline constexpr uint32 RadiaWorldProbeClipmapLimit = 6;

struct RadiaWorldProbeLayout {
    uint32 clipmaps = 0;
    // clipmap마다의 격자의 한 변이다.
    uint32 grid = 0;
    // atlas 한 변의 probe 수와, probe마다의 광선의 한 변이다.
    uint32 atlasProbes = 0;
    uint32 rays = 0;
    // 첫 clipmap의 반경(cm)과, 다음 clipmap이 커지는 배율이다.
    float extent = 0.0f;
    float scale = 1.0f;
    // 저장하는 빛에 곱하는 배율이다.
    float cachedPreExposure = 1.0f;

    bool operator==(const RadiaWorldProbeLayout&) const noexcept = default;

    uint32 CellCount() const noexcept {
        return clipmaps * grid * grid * grid;
    }

    uint32 MaxProbes() const noexcept {
        return atlasProbes * atlasProbes;
    }

    // 섞기 전의 빛과 맞은 거리, 테두리가 있는 빛의 atlas다.
    ROCKS_RENDERER_API IntVec2 TracedAtlasSize() const noexcept;
    ROCKS_RENDERER_API IntVec2 RadianceAtlasSize() const noexcept;
    // clipmap 칸의 크기(cm)와, probe의 광선이 시작하는 거리(칸의 대각선)다.
    ROCKS_RENDERER_API double CellSize(uint32 clipmap) const noexcept;
    ROCKS_RENDERER_API double StartDistance(uint32 clipmap) const noexcept;
};

// screenRays는 화면 probe의 칸 수의 한 변이다. world probe의 광선은 그보다 성기지 않다. atlas가
// 텍스처의 상한을 넘으면 probe 수를 줄인다.
ROCKS_RENDERER_API RadiaWorldProbeLayout MakeRadiaWorldProbeLayout(const RadiaSettings& settings,
                                                                   uint32 screenRays) noexcept;

// 한 갱신에 추적하는 양의 상한이다.
struct RadiaWorldProbeBudget {
    // 비용(RadiaWorldProbeCoarseCost·RadiaWorldProbeFineCost)의 합이다.
    uint32 cost = 0;
    uint32 traces = 0;
    uint32 tiles = 0;

    bool operator==(const RadiaWorldProbeBudget&) const noexcept = default;
};

// updateSpeed는 PostRadiaSettings::finalGatherLightingUpdateSpeed다.
ROCKS_RENDERER_API RadiaWorldProbeBudget
RadiaWorldProbeBudgetOf(const RadiaWorldProbeSettings& settings,
                        const RadiaWorldProbeLayout& layout, float updateSpeed) noexcept;

struct RadiaWorldProbeClipmap {
    // 격자의 낮은 쪽 모서리(world, cm)다.
    Vec3d corner;
    // 지난 갱신의 칸 = 이번 칸 + moved다. 격자의 한 변을 넘지 않는다(그만큼이면 겹치지 않는다).
    int32 moved[3] = {0, 0, 0};
};

// view 하나의 격자가 있는 자리다. 카메라를 따라 칸 단위로 움직인다.
class ROCKS_RENDERER_API RadiaWorldProbePlacement {
public:
    // 이번 자리를 정한다. 배치가 지난번과 다르거나 Invalidate 뒤면 처음부터 만든다(Resets).
    void Update(const RadiaWorldProbeLayout& layout, const Vec3d& camera) noexcept;

    // 다음 Update가 처음부터 만들게 한다.
    void Invalidate() noexcept {
        number_ = 0;
    }

    bool Resets() const noexcept {
        return number_ == 1;
    }

    // 갱신의 번호다. 처음부터 만들면 1이다. Update 전에는 0이다.
    uint32 Number() const noexcept {
        return number_;
    }

    const RadiaWorldProbeLayout& Layout() const noexcept {
        return layout_;
    }

    const RadiaWorldProbeClipmap& Clipmap(uint32 clipmap) const noexcept {
        return clipmaps_[clipmap];
    }

private:
    RadiaWorldProbeLayout layout_;
    RadiaWorldProbeClipmap clipmaps_[RadiaWorldProbeClipmapLimit];
    // 카메라가 있는 칸(칸 단위의 world)이다.
    Vec3d cameraCells_[RadiaWorldProbeClipmapLimit];
    uint32 number_ = 0;
};

} // namespace rocks::render
