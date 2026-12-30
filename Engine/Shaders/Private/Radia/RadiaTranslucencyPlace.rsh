// 간접광 볼륨의 칸이 보이는지와, 이번 프레임에 추적하는 자리다(Docs/Design/Renderer 37.5p절 4). 위치는 카메라에 상대적인
// world(cm)다. 표시와 추적이 같은 자리를 써야 한다.
#pragma once

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Radia/RadiaTranslucencyCommon.rsh"

// 깊이가 0인 자리는 되돌릴 수 없다(cm).
static const float RadiaTranslucencyMinDepth = 0.01;

// 칸 안의 자리 offset(칸 단위 0–1)의 위치다. 이번 프레임에 화면을 흔든 만큼까지 반투명 표면의 픽셀과 맞는다.
float3 RadiaTranslucencyPositionAt(uint3 cell, float3 offset) {
    const float2 pixel = (float2(cell.xy) + offset.xy) * float(RadiaTranslucencyRoot.translucencyControl.x);
    const float depth = max(RadiaTranslucencyDepthOf(float(cell.z) + offset.z), RadiaTranslucencyMinDepth);
    return ScreenToTranslatedWorld(viewRectMin + pixel, ConvertToDeviceZ(depth));
}

// 칸의 앞 slice가 그 둘레에서 가장 먼 표면보다 앞에 있는가다. 가려진 칸은 추적하지 않는다.
bool RadiaTranslucencyVisible(uint3 cell) {
    uint width = 0u;
    uint height = 0u;
    uint levels = 0u;
    radiaFurthestHzb.GetDimensions(0u, width, height, levels);
    // mip 0이 화면의 절반이므로 이 mip의 texel 하나가 칸 둘의 폭이다.
    const uint mip = min(firstbithigh(max(RadiaTranslucencyRoot.translucencyControl.x, 1u)), levels - 1u);
    const uint2 pixel = cell.xy * RadiaTranslucencyRoot.translucencyControl.x;
    const uint2 last = max(uint2(width, height) >> mip, 1u) - 1u;
    const float furthest = radiaFurthestHzb.Load(int3(int2(min(pixel >> (mip + 1u), last)), int(mip)));
    const float front = RadiaTranslucencyDepthOf(max(float(cell.z) - 1.0, 0.0));
    return front <= ConvertFromDeviceZ(max(furthest, 1.0e-12));
}

// 이번 프레임에 추적하는 칸 안의 자리다. 표면 바로 뒤로 넘어간 자리를 앞으로 당겨 벽 너머의 빛이 새지 않게 한다(UE
// ApplyDepthConstraintsToOffset).
float3 RadiaTranslucencyOffset(uint3 cell) {
    float3 offset = RadiaTranslucencyRoot.translucencyJitter.xyz;
    const float margin = RadiaTranslucencyRoot.translucencyJitter.w;
    if (margin >= 0.0) {
        const float2 pixel = (float2(cell.xy) + offset.xy) * float(RadiaTranslucencyRoot.translucencyControl.x);
        const int2 at = int2(viewRectMin + clamp(pixel, float2(0.0, 0.0), renderSize - 1.0));
        const float surface = ConvertFromDeviceZ(max(sceneDepth.Load(int3(at, 0)), 1.0e-12));
        const float delta = RadiaTranslucencySliceOf(surface) - margin - (float(cell.z) + offset.z);
        if (delta < 0.0 && -delta < RadiaTranslucencyRoot.translucencyTrace.z) {
            offset.z += delta;
        }
    }

    return offset;
}
