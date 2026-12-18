// 볼륨 구름 재구성 본문이다(Docs/Design/Renderer 44.5c절 VC3 — 설명은 VolumetricCloudReconstruct.rsf). 재구성 PS와
// 안개 판(44.5f절 VC6h3 — VolumetricCloudReconstructFog.rsf)이 같이 쓴다. include하는 쪽이 ViewConstants·
// VolumetricCloudConstants와 재구성 자원 다섯(traceColor·traceDepth·historyColor·historyDepth·halfDepth — 파라미터 생성
// 헤더)을 먼저 include한다.
#ifndef ROCKS_VOLUMETRIC_CLOUD_RECONSTRUCT_COMMON_RSH
#define ROCKS_VOLUMETRIC_CLOUD_RECONSTRUCT_COMMON_RSH

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"

static const float VolumetricCloudReconstructKilometersToCentimeters = 100000.0;
static const float VolumetricCloudReconstructCentimetersToKilometers = 0.00001;
// 안전 UV 여백(texel — UE 0.51)이다.
static const float VolumetricCloudReconstructValidTexels = 0.51;
// 이 거리(km)를 넘는 깊이는 구름 없음 깊이로 본다(UE FixupDepthDataSafe 60000 → MaxHalfFloat).
static const float VolumetricCloudReconstructMaxDepthKm = 60000.0;
static const float VolumetricCloudReconstructMaxHalfFloat = 65504.0;
// 이웃 찾기로 가는 상대 거리 차(UE 0.1)와 유한하지 않은 결과의 대체 깊이(UE 1000 km)다.
static const float VolumetricCloudReconstructDistanceThreshold = 0.1;
static const float VolumetricCloudReconstructFallbackDepthKm = 1000.0;
// 이웃 찾기·상자 제약 시작값(UE 99999999·999999999)이다.
static const float VolumetricCloudReconstructFarDistance = 99999999.0;
static const float VolumetricCloudReconstructBoxStart = 999999999.0;
// 하늘(장치 Z 0) 판정의 아래 끝이다(나눗셈이 무한이 되지 않게 이 값으로 자른다).
static const float VolumetricCloudReconstructMinDeviceZ = 0.000000000001;
// 추적 배수(재구성 → 추적 — Mode 0은 2)다.
static const uint VolumetricCloudReconstructTraceDownsample = 2u;
static const uint VolumetricCloudReconstructNeighborCount = 8u;
static const int2 VolumetricCloudReconstructNeighbors[8] = {int2(1, 0),  int2(1, 1),   int2(0, 1),  int2(-1, 1),
                                                            int2(-1, 0), int2(-1, -1), int2(0, -1), int2(1, -1)};

int2 VolumetricCloudReconstructTraceCoord(int2 coord) {
    return clamp(coord, int2(0, 0), int2(cloudTraceSize.xy) - int2(1, 1));
}

float4 VolumetricCloudReconstructLoadTraceColor(int2 coord) {
    return traceColor.Load(int3(VolumetricCloudReconstructTraceCoord(coord), 0));
}

float2 VolumetricCloudReconstructLoadTraceDepth(int2 coord) {
    return traceDepth.Load(int3(VolumetricCloudReconstructTraceCoord(coord), 0)).xy;
}

float2 VolumetricCloudReconstructTraceUv(float2 uv) {
    const float2 low = VolumetricCloudReconstructValidTexels * cloudTraceSize.zw;
    return clamp(uv, low, float2(1.0, 1.0) - low);
}

float2 VolumetricCloudReconstructHistoryUv(float2 uv) {
    const float2 low = VolumetricCloudReconstructValidTexels * cloudReconstructSize.zw;
    return clamp(uv, low, float2(1.0, 1.0) - low);
}

// 깊이가 60000 km를 넘으면 구름 없음 깊이다(UE FixupDepthDataSafe).
float2 VolumetricCloudReconstructFixupDepth(float2 depth) {
    return float2(depth.x > VolumetricCloudReconstructMaxDepthKm ? VolumetricCloudReconstructMaxHalfFloat : depth.x,
                  depth.y > VolumetricCloudReconstructMaxDepthKm ? VolumetricCloudReconstructMaxHalfFloat : depth.y);
}

// 재구성 픽셀 svPosition(재구성 텍스처 픽셀 중심)의 (휘도, 투과율)과 (앞 깊이 km, 깊이 버퍼 거리 km)다.
void VolumetricCloudReconstructShade(float4 svPosition, out float4 outColor, out float2 outDepth) {
    const float2 screenUv = svPosition.xy * cloudReconstructSize.zw;
    const float2 traceUv = VolumetricCloudReconstructTraceUv(screenUv);
    // history가 없거나 화면 밖이면 추적 bilinear다(UE SafeSampleTracing*).
    float4 color = traceColor.SampleLevel(traceColorSampler, traceUv, 0.0);
    float2 depth = traceDepth.SampleLevel(traceDepthSampler, traceUv, 0.0).xy;
    if (cloudReconstructControl.z != 0u) {
        const uint2 pixel = uint2(svPosition.xy);
        const uint2 tracePixel = pixel / VolumetricCloudReconstructTraceDownsample;
        const uint2 sub = pixel - tracePixel * VolumetricCloudReconstructTraceDownsample;
        const bool newSample = sub.x == cloudReconstructControl.x && sub.y == cloudReconstructControl.y;
        const float2 screenPosition = float2(screenUv.x * 2.0 - 1.0, 1.0 - screenUv.y * 2.0);

        // 추적 앞 깊이를 view Z로 근사해 직전 화면 UV를 구한다(UE :283–297).
        const float2 newDepthRaw = VolumetricCloudReconstructLoadTraceDepth(int2(tracePixel));
        const float frontKm = newDepthRaw.x;
        const float frontDeviceZ = ConvertToDeviceZ(frontKm * VolumetricCloudReconstructKilometersToCentimeters);
        const float4 previousClip = mul(float4(screenPosition, frontDeviceZ, 1.0), cloudClipToPrevClip);
        const float2 previousScreen = previousClip.xy / previousClip.w;
        const float2 previousUv = float2(previousScreen.x * 0.5 + 0.5, 0.5 - previousScreen.y * 0.5);
        const bool validPrevious = previousUv.x > 0.0 && previousUv.y > 0.0 && previousUv.x < 1.0 && previousUv.y < 1.0 &&
                                   frontKm >= cloudReconstructHistory.y;

        const float4 newColor = VolumetricCloudReconstructLoadTraceColor(int2(tracePixel));
        const float2 newDepth = VolumetricCloudReconstructFixupDepth(newDepthRaw);
        if (newSample) {
            color = newColor;
            depth = newDepth;
        } else if (validPrevious) {
            const float2 historyUv = VolumetricCloudReconstructHistoryUv(previousUv);
            const float4 history = historyColor.SampleLevel(historyColorSampler, historyUv, 0.0);
            color = float4(history.rgb * cloudReconstructHistory.x, history.a);
            depth = historyDepth.SampleLevel(historyDepthSampler, historyUv, 0.0).xy;

            // 픽셀 거리(km — 1/2 깊이)와 history 깊이 버퍼 거리가 크게 다르면 가장 가까운 이웃 추적 texel이다(UE :530–549).
            const float pixelDeviceZ = halfDepth.Load(int3(int2(pixel), 0));
            const float4 pixelPoint =
                mul(float4(screenPosition, max(pixelDeviceZ, VolumetricCloudReconstructMinDeviceZ), 1.0), cloudClipToTranslatedWorld);
            const float pixelKm = length(pixelPoint.xyz / pixelPoint.w) * VolumetricCloudReconstructCentimetersToKilometers;
            const bool searchNeighbors =
                pixelDeviceZ > 0.0 && abs(pixelKm - depth.y) > pixelKm * VolumetricCloudReconstructDistanceThreshold;
            if (searchNeighbors) {
                float closest = VolumetricCloudReconstructFarDistance;
                [unroll] for (uint index = 0u; index < VolumetricCloudReconstructNeighborCount; ++index) {
                    const int2 neighbor = int2(tracePixel) + VolumetricCloudReconstructNeighbors[index];
                    const float2 neighborDepth = VolumetricCloudReconstructLoadTraceDepth(neighbor);
                    const float neighborGap = abs(pixelKm - neighborDepth.y);
                    if (neighborGap < closest) {
                        closest = neighborGap;
                        color = VolumetricCloudReconstructLoadTraceColor(neighbor);
                        depth = neighborDepth;
                    }
                }
            } else if (cloudReconstructControl.w != 0u) {
                // 상자 제약(UE :551–577): 이웃 여덟과 새 표본의 색·깊이 범위로 자른다.
                float4 colorLow = VolumetricCloudReconstructBoxStart.xxxx;
                float4 colorHigh = float4(0.0, 0.0, 0.0, 0.0);
                float2 depthLow = VolumetricCloudReconstructBoxStart.xx;
                float2 depthHigh = float2(0.0, 0.0);
                [unroll] for (uint index = 0u; index < VolumetricCloudReconstructNeighborCount; ++index) {
                    const int2 neighbor = int2(tracePixel) + VolumetricCloudReconstructNeighbors[index];
                    const float4 neighborColor = VolumetricCloudReconstructLoadTraceColor(neighbor);
                    const float2 neighborDepth = VolumetricCloudReconstructLoadTraceDepth(neighbor);
                    colorLow = min(colorLow, neighborColor);
                    colorHigh = max(colorHigh, neighborColor);
                    depthLow = min(depthLow, neighborDepth);
                    depthHigh = max(depthHigh, neighborDepth);
                }

                colorLow = min(colorLow, newColor);
                colorHigh = max(colorHigh, newColor);
                depthLow = min(depthLow, newDepth);
                depthHigh = max(depthHigh, newDepth);
                color = clamp(color, colorLow, colorHigh);
                depth = clamp(depth, depthLow, depthHigh);
            }

            // 유한하지 않으면 구름 없음에 가까운 값이다(UE :580–585).
            if (!(IsFiniteValue(color) && IsFiniteValue(depth))) {
                color = float4(0.0, 0.0, 0.0, 1.0);
                depth = float2(VolumetricCloudReconstructFallbackDepthKm, VolumetricCloudReconstructFallbackDepthKm);
            }
        }
    }

    outColor = color;
    outDepth = depth;
}

#endif
