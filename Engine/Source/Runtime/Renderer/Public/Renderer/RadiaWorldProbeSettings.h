#pragma once

#include <Base/Types.h>

namespace rocks::render {

// world probe 캐시의 설정이다(Docs/Design/Renderer 37.5n절 8 — CVar render.radia.world_probe.*,
// 괄호는 UE r.Lumen.ScreenProbeGather.RadianceCache.*, r.Lumen.RadianceCache.*).
struct RadiaWorldProbeSettings {
    // 끄면 화면 probe의 광선을 끝까지 추적한다(r.Lumen.ScreenProbeGather.RadianceCache).
    bool enabled = true;
    // clipmap의 수(1–6)와, 첫 clipmap의 반경(cm), 다음 clipmap이 커지는 배율이다
    // (NumClipmaps·ClipmapWorldExtent·ClipmapDistributionBase).
    uint32 clipmaps = 4;
    float clipmapExtent = 2500.0f;
    float clipmapScale = 2.0f;
    // clipmap마다의 격자의 한 변(8–64)이다(GridResolution).
    uint32 gridResolution = 48;
    // probe를 담는 atlas 한 변의 probe 수와, probe마다의 광선의 한 변이다. 2의 거듭제곱으로 올린다
    // (ProbeAtlasResolutionInProbes·ProbeResolution).
    uint32 atlasResolution = 128;
    uint32 probeResolution = 32;
    // 한 프레임에 다시 추적하는 probe의 수다. 절반 해상도로 추적하는 probe는 넷을 하나로 센다
    // (NumProbesToTraceBudget).
    uint32 traceBudget = 100;
    // 쓰지 않는 probe를 이만큼의 갱신 동안 둔다(NumFramesToKeepCachedProbes).
    uint32 keepFrames = 8;
    // 먼 빛이 있다고 보는 구의 반지름이다(칸의 대각선 대비 — ReprojectionRadiusScale).
    float reprojectionRadius = 1.5f;
    // 카메라에서 이 거리(cm)보다 먼 probe는 절반 해상도로 추적한다(DownsampleDistanceFromCamera).
    float downsampleDistance = 4000.0f;
    // 이웃 probe와 섞는다. 맞은 자리의 방향이 이 각(도)을 넘게 다르면 섞지 않는다
    // (SpatialFilterProbes·SpatialFilterMaxRadianceHitAngle — UE의 값은 라디안이다).
    bool spatialFilter = true;
    float spatialFilterMaxHitAngle = 11.46f;
    // 프레임마다 쓰는 probe를 모두 추적한다(ForceFullUpdate).
    bool updateAll = false;

    bool operator==(const RadiaWorldProbeSettings&) const noexcept = default;
};

} // namespace rocks::render
