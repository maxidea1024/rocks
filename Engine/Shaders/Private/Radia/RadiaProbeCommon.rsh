// Radia 화면 probe의 CS들이 함께 쓰는 함수다(Docs/Design/Renderer 37.5m절, UE LumenScreenProbeCommon.ush). 파라미터 묶음은
// RadiaProbe이고, CS마다 자기가 쓰는 자원만 묶인다. 광선 추적 CS는 맨 앞에서 RADIA_RAY_TRACE를 1로 정의해 같은 이름의
// 자원을 RadiaRayTrace 묶음에서 받는다(Radia/RadiaRayTrace.rsh).
//
// probe의 번호는 atlas를 줄마다 센 것이다. 타일의 probe는 y × 폭 + x이고 더 놓은 것은 타일 수부터다. "픽셀"은 view
// 사각형 안의 좌표다. 위치는 카메라에 상대적인 world(cm)다. "칸"은 구를 나눈 것 하나다.
//
// root 상수 RadiaProbeRoot: probeGrid = (타일의 폭, 높이, atlas의 높이, 타일 한 변의 픽셀 수), probeTrace = (한 변의 칸 수,
// 타일 안에서 고른 픽셀 x, y, 순서 번호), probeControl = (probe 수의 상한, RadiaProbeFlag*, 화면 추적의 걸음 수, surface
// cache 한 변의 texel 수), probeScreen = (물체의 두께 ÷ 깊이, 지난 깊이와의 허용 오차 ÷ 깊이, 최대 거리(cm), 쏘지 않는 칸의
// 확률), probePreviousColor = 지난 화면 UV → 장면 색 UV의 (배율, 이동), probeField = (표면에서 띄우는 거리(cm), 객체마다의
// 거리장을 추적하는 거리(cm), surface cache의 빛에 곱할 배율, 0), probeFeedback = (되먹임의 타일 크기와 그 안의 자리 x, y를
// 8 bit씩, 이 view의 첫 줄, 막힌 광선에 더하는 하늘의 비율 r | g << 16과 b(half)), probeScale = (되먹임의 단계에 더하는 값,
// 지난 장면 색에 곱할 배율, 하늘을 다 더하는 거리(cm), 카메라에서 이 거리(cm)부터 객체마다의 거리장을 쓰지 않는다)이다.
// 빛을 모으는 CS(RadiaProbeComposite·RadiaProbeFilter·RadiaProbeIrradiance·RadiaProbeRough)에서 probeScreen은 (광선 하나의
// 밝기의 상한, 섞지 않는 각도(라디안), 깊이 차이의 배율, 거친 반사의 빛에 섞는 줄인 격자의 비율)이고 그 뒤는 쓰지 않는다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#if defined(RADIA_RAY_TRACE)
#include "/Engine/Generated/RendererShaders/RadiaRayTraceParameters.rsh"
#else
#include "/Engine/Generated/RendererShaders/RadiaProbeParameters.rsh"
#endif
#include "/Engine/Generated/RendererShaders/RadiaProbeConstants.rsh"
#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RadiaProbeLayout.h"

// 순서 번호가 되풀이하는 길이다.
static const uint RadiaProbeSequence = 8u;

bool RadiaProbeHas(uint flag) {
    return (RadiaProbeRoot.probeControl.y & flag) != 0u;
}

// 확산 간접광 텍스처에서 짧은 거리 AO의 칸이다. 거친 반사의 칸이 있으면 그 아래다.
uint RadiaGatherOcclusionRow() {
    return RadiaProbeHas(RadiaProbeFlagGBuffer) ? RadiaGatherRoughRow + 1u : RadiaGatherRoughRow;
}

// 타일의 probe 수다. 더 놓은 probe의 첫 번호이기도 하다.
uint RadiaProbeTileCount() {
    return RadiaProbeRoot.probeGrid.x * RadiaProbeRoot.probeGrid.y;
}

uint RadiaProbeIndex(uint2 tile) {
    return tile.y * RadiaProbeRoot.probeGrid.x + tile.x;
}

uint2 RadiaProbeAtlasOf(uint index) {
    return uint2(index % RadiaProbeRoot.probeGrid.x, index / RadiaProbeRoot.probeGrid.x);
}

// 타일의 probe가 보는 픽셀이다.
uint2 RadiaProbeTilePixel(uint2 tile) {
    return min(tile * RadiaProbeRoot.probeGrid.w + RadiaProbeRoot.probeTrace.yz, uint2(renderSize) - 1u);
}

uint PackRadiaProbePair(uint2 value) {
    return value.x | (value.y << 16u);
}

uint2 UnpackRadiaProbePair(uint packed) {
    return uint2(packed & 0xFFFFu, packed >> 16u);
}

float4 EncodeRadiaProbeNormal(float3 normal, bool foliage) {
    return float4(EncodeOctahedral(normal) * 0.5 + 0.5, foliage ? 1.0 : 0.0, 0.0);
}

struct RadiaProbeNormal {
    float3 normal;
    bool foliage;
};

RadiaProbeNormal DecodeRadiaProbeNormal(float4 encoded) {
    RadiaProbeNormal decoded;
    decoded.normal = DecodeOctahedral(encoded.xy * 2.0 - 1.0);
    decoded.foliage = encoded.z > 0.5;
    return decoded;
}

// ---- 광선 ----

// level 1의 칸은 네 조각 가운데 하나이고, 좌표는 두 배로 나눈 격자의 것이다.
struct RadiaProbeRay {
    uint2 cell;
    uint level;
};

uint PackRadiaProbeRay(RadiaProbeRay ray) {
    return ray.cell.x | (ray.cell.y << RadiaProbeRayYShift) | (ray.level << RadiaProbeRayLevelShift);
}

RadiaProbeRay UnpackRadiaProbeRay(uint packed) {
    RadiaProbeRay ray;
    ray.cell = uint2(packed & RadiaProbeRayMask, (packed >> RadiaProbeRayYShift) & RadiaProbeRayMask);
    ray.level = packed >> RadiaProbeRayLevelShift;
    return ray;
}

// probe마다, 순서마다 칸 안의 자리를 옮긴다.
float2 RadiaProbeRayOffset(uint2 probe) {
    const uint2 seed = HashPcg3D16(int3(int2(probe), 0)).xy;
    return Hammersley16(RadiaProbeRoot.probeTrace.w % RadiaProbeSequence, RadiaProbeSequence, seed);
}

float3 RadiaProbeRayDirection(RadiaProbeRay ray, float2 offset) {
    const float cells = float(RadiaProbeRoot.probeTrace.x << ray.level);
    return DecodeEqualAreaOctahedral((float2(ray.cell) + offset) / cells);
}

// ---- 맞은 거리 ----

struct RadiaProbeHit {
    // 맞은 자리, 또는 추적을 멈춘 자리까지의 거리(cm)다.
    float distanceAlong;
    bool found;
    // 맞은 표면이 probe에서 볼 때 움직인다.
    bool moving;
};

uint PackRadiaProbeHit(RadiaProbeHit hit) {
    return (asuint(max(hit.distanceAlong, 0.0)) & ~RadiaProbeHitFlags) | (hit.found ? RadiaProbeHitFound : 0u) |
           (hit.moving ? RadiaProbeHitMoving : 0u);
}

RadiaProbeHit UnpackRadiaProbeHit(uint packed) {
    RadiaProbeHit hit;
    hit.distanceAlong = asfloat(packed & ~RadiaProbeHitFlags);
    hit.found = (packed & RadiaProbeHitFound) != 0u;
    hit.moving = (packed & RadiaProbeHitMoving) != 0u;
    return hit;
}
