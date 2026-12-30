// 표면에서 directional 광원 쪽으로 메시마다의 거리장과 지형의 카드를 추적한다(Docs/Design/Renderer 37.5i절 4·37.5s절 5). RadiaTileLighting.rsh의
// 자원과 거리장 객체·격자의 자원(RadiaLighting 묶음)을 쓴다.
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldShadowTrace.rsh"
#include "/Engine/Private/Radia/RadiaHeightfieldTrace.rsh"
#include "/Engine/Private/Radia/RadiaShadowGrid.rsh"

// 광원의 격자에서 표면이 드는 타일의 목록이다. 격자가 없거나 타일을 쓸 수 없으면 거짓이다. position은 첫 view의
// 카메라에 상대적인 world다. list = (목록의 시작, 객체 수)다.
bool FindRadiaShadowList(uint lightIndex, float3 position, out uint2 list) {
    const uint4 limits = RadiaLightingRoot.lightingLimits;
    bool found = false;
    list = uint2(0u, 0u);
    [loop]
    for (uint index = 0u; index < limits.y && !found; ++index) {
        const RadiaShadowGrid grid = LoadRadiaShadowGrid(limits.z, index);
        if (grid.light == lightIndex) {
            uint tile = 0u;
            found = FindRadiaShadowTile(grid, RadiaShadowFromView(grid, position), tile);
            if (found) {
                list = radiaShadowTileList.Load2(tile * RadiaShadowTileUints * 4u);
            }

            // 광원마다 격자는 하나다.
            break;
        }
    }

    return found && list.x != RadiaShadowNoList;
}

// 목록의 객체를 지나 광원에 닿는 빛의 몫이다. toLight는 단위 벡터다.
float TraceRadiaMeshShadow(uint2 list, float3 position, float3 toLight, float NoL) {
    const float bias = RadiaLightingRoot.lightingMesh.x;
    const float3 cameraHigh = radiaLightingViews.Load(RadiaLightingViewCameraHigh).xyz;
    const float3 cameraLow = radiaLightingViews.Load(RadiaLightingViewCameraLow).xyz;
    // 비스듬한 빛일수록 표면에서 멀리 시작한다.
    const float3 start = position + toLight * (bias + 2.0 * bias * saturate(1.0 - NoL));
    const float reach = RadiaLightingRoot.lightingScale.z;
    RadiaHeightfieldTracing tracing;
    tracing.atlasSize = RadiaLightingRoot.lightingScale.w;
    tracing.steps = RadiaLightingRoot.lightingLimits.w;
    tracing.bias = RadiaLightingRoot.lightingMesh.w;
    float visibility = 1.0;
    [loop]
    for (uint index = 0u; index < list.y && visibility > 0.0; ++index) {
        const uint caster = radiaShadowObjectList.Load((list.x + index) * 4u);
        float traced = 1.0;
        [branch]
        if ((caster & RadiaHeightfieldEntry) != 0u) {
            const RadiaHeightfieldHit hit =
                TraceRadiaHeightfield(LoadRadiaCard(caster & RadiaHeightfieldCardMask), cameraHigh, cameraLow, start,
                                      toLight, 0.0, reach, tracing);
            traced = hit.found ? 0.0 : 1.0;
        } else {
            const DistanceFieldObject object = LoadDistanceFieldObject(caster);
            traced = TraceDistanceFieldObjectShadow(
                object, DistanceFieldRelativePosition(object, cameraHigh, cameraLow + start), toLight, reach);
        }

        visibility = min(visibility, traced);
        visibility = visibility < DistanceFieldShadowMinimum ? 0.0 : visibility;
    }

    return visibility;
}
