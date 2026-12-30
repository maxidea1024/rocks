// radiosity 광선 하나를 고르고 가져온 빛을 적는 부분이다(Docs/Design/Renderer 37.5k절 4). 거리장을 추적하는
// RadiaRadiosityTrace.rsf와 광선 추적 장면에 쏘는 RadiaRadiosityRayTrace.rsf가 함께 쓴다. 밝기에는 고정 노출 배율이
// 곱해져 있다.
//
// 사용 예:
//   RadiosityTrace trace;
//   if (LoadRadiosityTrace(groupId, groupIndex, trace)) {
//       float3 radiance = float3(0.0, 0.0, 0.0);
//       [branch]
//       if (trace.surface.valid) { radiance = ...; }
//       StoreRadiosityTrace(trace, radiance);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaRadiosityCommon.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"

struct RadiosityTrace {
    // 표면이 없는 texel이면 valid가 거짓이고 direction은 뜻이 없다. 위치는 표의 0번 view의 카메라에 상대적이다.
    RadiositySurface surface;
    float3 direction;
    // 광선 atlas의 자리와, 이 페이지의 간접광을 비춘 횟수다.
    uint2 target;
    uint count;
};

// 이 thread가 맡은 광선이다. 없으면 거짓이다.
bool LoadRadiosityTrace(uint3 groupId, uint groupIndex, out RadiosityTrace trace) {
    trace = (RadiosityTrace)0;
    const uint4 control = RadiaRadiosityRoot.radiosityControl;
    const uint4 sizes = RadiaRadiosityRoot.radiosityLayout;
    const RadiosityRay ray = LocateRadiosityRay(UnwrapLinearGroupId(groupId), groupIndex);
    const bool inside =
        ray.inside && ray.tileIndex < radiosityCounts.Load((RadiaLightingStateLightTiles + control.y) * 4u);
    if (inside) {
        const RadiosityTile tile =
            LoadRadiosityTile(radiosityViewTileList.Load((control.y * control.z + ray.tileIndex) * 4u));
        const uint2 probeInTile = ray.cellInBlock / sizes.y;
        const uint2 texel = tile.pageTexel + (probeInTile << sizes.x) + RadiosityJitter(tile.count);
        trace.surface = LoadRadiositySurface(tile.card, tile.cardPosition, tile.page, texel);
        trace.target = RadiosityRayCorner(tile) + ray.cellInBlock;
        trace.count = tile.count;
        if (trace.surface.valid) {
            const uint2 probe = (RadiosityPageInCard(tile.page) + texel) >> sizes.x;
            trace.direction =
                RadiosityRayDirection(tile, trace.surface.normal, probe, ray.cellInBlock % sizes.y);
        }
    }

    return inside;
}

// 아무것도 맞지 않은 광선이 가져오는 하늘이다.
float3 RadiositySky(float3 direction) {
    float3 radiance = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        radiance = SkyLightingCubeReflection(radiaSkyCube, radiaSkyCubeSampler, direction, 0.0) *
                   RadiaRadiosityRoot.radiosityScale.x;
    }

    return radiance;
}

void StoreRadiosityTrace(RadiosityTrace trace, float3 radiance) {
    // 화면의 노출로 본 밝기를 자른다.
    const float limit = RadiaRadiosityRoot.radiosityTrace.w * RadiaRadiosityRoot.radiosityScale.x / preExposure;
    const float brightest = max(radiance.x, max(radiance.y, radiance.z));
    const float3 kept = brightest > limit ? radiance * (limit / brightest) : radiance;
    radiosityRaysTarget[trace.target] = QuantizeRadiaLighting(kept, trace.target, trace.count);
}
