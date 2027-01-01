// 볼륨 구름 재구성 본문이다(Docs/Design/Renderer 44.5c절 VC3 — 설명은 VolumetricCloudReconstruct.rsf). 재구성 PS와
// 안개 판(44.5f절 VC6h3 — VolumetricCloudReconstructFog.rsf)이 같이 쓴다. include하는 쪽이 ViewConstants·
// VolumetricCloudConstants와 재구성 자원 일곱(traceColor·traceDepth·historyColor·historyDepth·halfDepth·
// traceSecondary·historySecondary — 파라미터 생성 헤더)을 먼저 include한다. min/max 판(44.5g절 VC8c)은
// VolumetricCloudReconstructShadeMinMax, Mode 2 판(44.5g절 VC8e1)은 VolumetricCloudReconstructShadeFull이다.
#ifndef ROCKS_VOLUMETRIC_CLOUD_RECONSTRUCT_COMMON_RSH
#define ROCKS_VOLUMETRIC_CLOUD_RECONSTRUCT_COMMON_RSH

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"
#include "/Engine/Shared/VolumetricCloudReconstructDefinitions.h"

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
// min/max 판의 새 표본 문턱(UE ThresholdToNewSampleKm 2)과 closest 깊이 차 문턱(UE 1 km)이다.
static const float VolumetricCloudReconstructNewSampleThresholdKm = 2.0;
static const float VolumetricCloudReconstructClosestDeltaKm = 1.0;
// 끄는 거리 안에서 두 문턱의 상대 상한이다(44.5g절 VC8c 9 — UE와 다르다). km 고정 문턱만으로는 수백 m 앞의 수백 m
// 물체가 걸리지 않아 다른 깊이의 history가 남는다.
static const float VolumetricCloudReconstructNearRelativeDelta = 0.1;
// 가까운 물체 둘레의 이웃 평균(44.5g절 VC8c 10 — UE와 다르다)이 표본 자리까지의 거리(추적 텍셀)에 주는 감쇠다.
static const float VolumetricCloudReconstructNearFalloff = 1.5;
// 가까운 구름·물체의 history를 자르는 폭(이웃 표본의 표준편차 배수)이다.
static const float VolumetricCloudReconstructNearDeviations = 1.0;
// 가까운 구름에서 이번에 추적한 픽셀이 새 표본을 섞는 몫이다(44.5g절 VC8c 13 — 나머지는 자른 history).
static const float VolumetricCloudReconstructNearSampleWeight = 0.3;
// 이웃 찾기·상자 제약 시작값(UE 99999999·999999999)이다.
static const float VolumetricCloudReconstructFarDistance = 99999999.0;
static const float VolumetricCloudReconstructBoxStart = 999999999.0;
// 하늘(장치 Z 0) 판정의 아래 끝이다(나눗셈이 무한이 되지 않게 이 값으로 자른다).
static const float VolumetricCloudReconstructMinDeviceZ = 0.000000000001;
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

float4 VolumetricCloudReconstructFixupDepth4(float4 depth) {
    return float4(VolumetricCloudReconstructFixupDepth(depth.xy), VolumetricCloudReconstructFixupDepth(depth.zw));
}

// 추적 앞 깊이 frontKm(광선 거리)의 점이 직전 화면 어디였는지 구한다(UE :283–297). UE는 광선 거리를 view Z로 쓴다. 그러면
// 화면 가장자리에서 구름을 더 멀게 보아(시야각 90°의 끝에서 1.4배) 카메라가 빨리 움직일 때 덜 옮기므로, view Z가 1 cm인
// 점까지의 거리로 나눠 바꾼다(44.5g절 VC8c 11). 직전 UV가 화면 안이고 앞 깊이가 재투영 시작 거리 이상이면 참이다.
bool VolumetricCloudReconstructPreviousUv(float2 screenPosition, float frontKm, out float2 previousUv) {
    const float4 unitPoint = mul(float4(screenPosition, ConvertToDeviceZ(1.0), 1.0), cloudClipToTranslatedWorld);
    const float distancePerDepth = max(length(unitPoint.xyz / unitPoint.w), 1.0);
    const float frontDeviceZ =
        ConvertToDeviceZ(frontKm * VolumetricCloudReconstructKilometersToCentimeters / distancePerDepth);
    const float4 previousClip = mul(float4(screenPosition, frontDeviceZ, 1.0), cloudClipToPrevClip);
    const float2 previousScreen = previousClip.xy / previousClip.w;
    previousUv = float2(previousScreen.x * 0.5 + 0.5, 0.5 - previousScreen.y * 0.5);
    return previousUv.x > 0.0 && previousUv.y > 0.0 && previousUv.x < 1.0 && previousUv.y < 1.0 &&
           frontKm >= cloudReconstructHistory.y;
}

// 재구성 픽셀 svPosition(재구성 텍스처 픽셀 중심)의 (휘도, 투과율)과 (앞 깊이 km, 깊이 버퍼 거리 km)다.
void VolumetricCloudReconstructShade(float4 svPosition, out float4 outColor, out float2 outDepth) {
    const float2 screenUv = svPosition.xy * cloudReconstructSize.zw;
    const float2 traceUv = VolumetricCloudReconstructTraceUv(screenUv);
    // history가 없거나 화면 밖이면 추적 bilinear다(UE SafeSampleTracing*).
    float4 color = traceColor.SampleLevel(traceColorSampler, traceUv, 0.0);
    float2 depth = traceDepth.SampleLevel(traceDepthSampler, traceUv, 0.0).xy;
    if (cloudReconstructControl.z != 0u) {
        // 재구성 → 추적 배수(cloudTraceLayout.z — Mode 0은 2, 44.5g절 VC8e1)다.
        const uint downsample = cloudTraceLayout.z;
        const uint2 pixel = uint2(svPosition.xy);
        const uint2 tracePixel = pixel / downsample;
        const uint2 sub = pixel - tracePixel * downsample;
        const bool newSample = sub.x == cloudReconstructControl.x && sub.y == cloudReconstructControl.y;
        const float2 screenPosition = float2(screenUv.x * 2.0 - 1.0, 1.0 - screenUv.y * 2.0);

        const float2 newDepthRaw = VolumetricCloudReconstructLoadTraceDepth(int2(tracePixel));
        float2 previousUv;
        const bool validPrevious = VolumetricCloudReconstructPreviousUv(screenPosition, newDepthRaw.x, previousUv);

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

// 끄는 거리 안의 구름·물체가 있는 픽셀의 이번 표본 요약이다(44.5g절 VC8c 10): 추적 텍셀 아홉 가운데 closest·furthest
// 깊이가 가운데 텍셀과 비슷한 것만 본다. average는 표본 자리까지의 거리로 가중한 평균, low·high는 평균 ± 표준편차다.
struct VolumetricCloudReconstructNear {
    float4 average;
    float4 low;
    float4 high;
    float4 averageClosest;
    float4 lowClosest;
    float4 highClosest;
};

VolumetricCloudReconstructNear VolumetricCloudReconstructGatherNear(uint2 pixel, uint2 tracePixel, float4 centerDepth,
                                                                    float4 centerColor, float4 centerClosest) {
    const float downsample = float(cloudTraceLayout.z);
    // 가운데 텍셀의 표본 자리 → 이 픽셀(추적 텍셀 단위)이다.
    const float2 fromSample = (float2(pixel) - float2(tracePixel) * downsample - float2(cloudReconstructControl.xy)) / downsample;
    const float2 similar = centerDepth.zw * VolumetricCloudReconstructNearRelativeDelta;
    float total = exp(-VolumetricCloudReconstructNearFalloff * dot(fromSample, fromSample));
    // 분산은 가운데 값과의 차로 센다(밝은 휘도에서 자릿수를 잃지 않게).
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float4 squares = sum;
    float4 sumClosest = sum;
    float4 squaresClosest = sum;
    [unroll] for (uint index = 0u; index < VolumetricCloudReconstructNeighborCount; ++index) {
        const int2 neighbor = VolumetricCloudReconstructNeighbors[index];
        const int3 texel = int3(VolumetricCloudReconstructTraceCoord(int2(tracePixel) + neighbor), 0);
        const float2 difference = abs(VolumetricCloudReconstructFixupDepth4(traceDepth.Load(texel)).zw - centerDepth.zw);
        const float4 color = traceColor.Load(texel);
        const float4 closest = traceSecondary.Load(texel);
        const bool use = all(difference <= similar) && IsFiniteValue(color) && IsFiniteValue(closest);
        const float2 toSample = fromSample - float2(neighbor);
        const float weight = use ? exp(-VolumetricCloudReconstructNearFalloff * dot(toSample, toSample)) : 0.0;
        const float4 delta = use ? color - centerColor : float4(0.0, 0.0, 0.0, 0.0);
        const float4 deltaClosest = use ? closest - centerClosest : float4(0.0, 0.0, 0.0, 0.0);
        sum += delta * weight;
        squares += delta * delta * weight;
        sumClosest += deltaClosest * weight;
        squaresClosest += deltaClosest * deltaClosest * weight;
        total += weight;
    }

    const float4 mean = sum / total;
    const float4 meanClosest = sumClosest / total;
    const float4 range = VolumetricCloudReconstructNearDeviations * sqrt(max(squares / total - mean * mean, 0.0));
    const float4 rangeClosest =
        VolumetricCloudReconstructNearDeviations * sqrt(max(squaresClosest / total - meanClosest * meanClosest, 0.0));
    VolumetricCloudReconstructNear gathered;
    gathered.average = centerColor + mean;
    gathered.low = gathered.average - range;
    gathered.high = gathered.average + range;
    gathered.averageClosest = centerClosest + meanClosest;
    gathered.lowClosest = gathered.averageClosest - rangeClosest;
    gathered.highClosest = gathered.averageClosest + rangeClosest;
    return gathered;
}

// 이번 표본과 같은 자리의 history가 얼마나 다른지 이웃 아홉의 평균으로 센 값 가운데 history에 더할 몫이다(44.5g절
// VC8c 15·17).
struct VolumetricCloudReconstructShift {
    float4 color;
    float4 closest;
};

VolumetricCloudReconstructShift VolumetricCloudReconstructGatherShift(uint2 pixel, uint2 tracePixel, float2 historyUv,
                                                                      float4 centerDepth) {
    const float downsample = float(cloudTraceLayout.z);
    const float2 fromSample = (float2(pixel) - float2(tracePixel) * downsample - float2(cloudReconstructControl.xy)) / downsample;
    const float2 similar = centerDepth.zw * VolumetricCloudReconstructNearRelativeDelta;
    const float4 exposure = float4(cloudReconstructHistory.xxx, 1.0);
    VolumetricCloudReconstructShift shift;
    shift.color = float4(0.0, 0.0, 0.0, 0.0);
    shift.closest = shift.color;
    float total = 0.0;
    [unroll] for (uint index = 0u; index <= VolumetricCloudReconstructNeighborCount; ++index) {
        int2 neighbor = int2(0, 0);
        if (index < VolumetricCloudReconstructNeighborCount) {
            neighbor = VolumetricCloudReconstructNeighbors[index];
        }

        const int3 texel = int3(VolumetricCloudReconstructTraceCoord(int2(tracePixel) + neighbor), 0);
        const float2 difference = abs(VolumetricCloudReconstructFixupDepth4(traceDepth.Load(texel)).zw - centerDepth.zw);
        const float2 toSample = float2(neighbor) - fromSample;
        const float2 uv =
            VolumetricCloudReconstructHistoryUv(historyUv + toSample * downsample * cloudReconstructSize.zw);
        const float4 delta = traceColor.Load(texel) - historyColor.SampleLevel(historyColorSampler, uv, 0.0) * exposure;
        const float4 deltaClosest =
            traceSecondary.Load(texel) - historySecondary.SampleLevel(historySecondarySampler, uv, 0.0) * exposure;
        if (all(difference <= similar) && IsFiniteValue(delta) && IsFiniteValue(deltaClosest)) {
            const float weight = exp(-VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_FALLOFF * dot(toSample, toSample));
            shift.color += delta * weight;
            shift.closest += deltaClosest * weight;
            total += weight;
        }
    }

    const float scale = total > 0.0 ? VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_SHARE / total : 0.0;
    shift.color *= scale;
    shift.closest *= scale;
    return shift;
}

float4 VolumetricCloudReconstructApplyShift(float4 history, float4 shift) {
    const float4 moved = max(history + shift, 0.0);
    return float4(moved.rgb, min(moved.a, 1.0));
}

// min/max 판(44.5g절 VC8c — UE :395–493 CLOUD_MIN_AND_MAX_DEPTH): (휘도, 투과율), closest (휘도, 투과율), 깊이
// (앞, 장면 = furthest, closest, furthest) km다. 새·history 깊이 가운데 하나라도 끄는 거리(cloudReconstructHistory.z)
// 아래면 disocclusion을 보고, history를 쓴 픽셀은 closest 깊이 차가 1 km를 넘으면 새 표본이다. 그 거리 안에 물체나
// 구름(이번이나 history의 앞 깊이)이 있으면 이웃 아홉의 요약을 쓴다(VC8c 10 — UE와 다르다): 새 표본은 평균이고,
// history는 평균 ± 표준편차로 자르며, 이번에 추적한 자리는 자른 history에 표본을 섞는다(VC8c 13). 구름 속에서는 카메라·물체가 움직이면 밝기가 프레임마다 바뀌어 네 프레임에 걸쳐 갈리는
// history가 늦고, 새 표본만 쓰는 물체 둘레와 어긋난다. 그 밖에는 상자 제약이 없다(UE와 같다).
void VolumetricCloudReconstructShadeMinMax(float4 svPosition, out float4 outColor, out float4 outSecondary,
                                           out float4 outDepth) {
    const float2 screenUv = svPosition.xy * cloudReconstructSize.zw;
    const float2 traceUv = VolumetricCloudReconstructTraceUv(screenUv);
    // history가 없거나 직전 UV가 화면 밖이면 추적 bilinear다(UE :500–507).
    float4 color = traceColor.SampleLevel(traceColorSampler, traceUv, 0.0);
    float4 secondary = traceSecondary.SampleLevel(traceSecondarySampler, traceUv, 0.0);
    float4 depth = traceDepth.SampleLevel(traceDepthSampler, traceUv, 0.0);
    if (cloudReconstructControl.z != 0u) {
        const uint downsample = cloudTraceLayout.z;
        const uint2 pixel = uint2(svPosition.xy);
        const uint2 tracePixel = pixel / downsample;
        const uint2 sub = pixel - tracePixel * downsample;
        const bool traced = sub.x == cloudReconstructControl.x && sub.y == cloudReconstructControl.y;
        bool newSample = false;
        const float2 screenPosition = float2(screenUv.x * 2.0 - 1.0, 1.0 - screenUv.y * 2.0);
        const int3 traceTexel = int3(VolumetricCloudReconstructTraceCoord(int2(tracePixel)), 0);
        const float4 newDepthRaw = traceDepth.Load(traceTexel);
        float2 previousUv;
        const bool validPrevious = VolumetricCloudReconstructPreviousUv(screenPosition, newDepthRaw.x, previousUv);
        const float2 historyUv = VolumetricCloudReconstructHistoryUv(previousUv);
        const float4 newColor = traceColor.Load(traceTexel);
        const float4 newSecondary = traceSecondary.Load(traceTexel);
        const float4 newDepth = VolumetricCloudReconstructFixupDepth4(newDepthRaw);
        const float4 historyDepthValue =
            VolumetricCloudReconstructFixupDepth4(historyDepth.SampleLevel(historyDepthSampler, historyUv, 0.0));

        // 깊이 차가 큰 픽셀의 closest 쪽, 가려졌다 드러난 곳, 새로 가려진 곳은 새 표본이다(UE :400–431).
        const float disableKm = cloudReconstructHistory.z;
        const bool applyDisocclusion = any(newDepth.yzw < disableKm) || any(historyDepthValue.yzw < disableKm);
        float closestDeltaKm = VolumetricCloudReconstructClosestDeltaKm;
        if (applyDisocclusion) {
            const float threshold = min(VolumetricCloudReconstructNewSampleThresholdKm,
                                        newDepth.y * VolumetricCloudReconstructNearRelativeDelta);
            closestDeltaKm = min(closestDeltaKm, newDepth.z * VolumetricCloudReconstructNearRelativeDelta);
            const bool edge = abs(newDepth.z - newDepth.w) > threshold &&
                              abs(newDepth.z - newDepth.y) < abs(newDepth.w - newDepth.y);
            const bool moved =
                historyDepthValue.y < newDepth.y - threshold || historyDepthValue.y > newDepth.y + threshold;
            newSample = newSample || edge || moved;
        }

        VolumetricCloudReconstructNear gathered;
        gathered.average = newColor;
        gathered.averageClosest = newSecondary;
        gathered.low = newColor;
        gathered.lowClosest = newSecondary;
        gathered.high = newColor;
        gathered.highClosest = newSecondary;
        // 이번 표본은 하늘인데 history에 가까운 구름이 남은 픽셀도 자른다(44.5g절 VC8c 12). 하늘의 깊이로 재투영하면
        // 옆으로 지나간 구름이 옛 자리에 남고, 장면 깊이는 둘 다 하늘이라 위 비교로는 드러나지 않는다.
        const bool nearCloud = newDepth.x < disableKm || historyDepthValue.x < disableKm;
        const bool gather = applyDisocclusion || nearCloud;
        // 가까운 것이 없으면 이번에 추적한 자리는 표본 그대로다. 가까우면 그 자리만 잡음이 살아 네 픽셀 간격의 점으로
        // 보이므로 다른 자리와 같은 규칙을 따른다(44.5g절 VC8c 13).
        newSample = newSample || (traced && (!gather || !validPrevious));
        [branch] if (gather) {
            gathered = VolumetricCloudReconstructGatherNear(pixel, tracePixel, newDepth, newColor, newSecondary);
        }

        if (newSample) {
            color = gathered.average;
            secondary = gathered.averageClosest;
            depth = newDepth;
        } else if (validPrevious) {
            if (abs(newDepth.z - historyDepthValue.z) > closestDeltaKm) {
                // disocclusion이 놓친 경계다(UE :474–484).
                color = gathered.average;
                secondary = gathered.averageClosest;
                depth = newDepth;
            } else {
                const float4 history = historyColor.SampleLevel(historyColorSampler, historyUv, 0.0);
                const float4 historyClosest = historySecondary.SampleLevel(historySecondarySampler, historyUv, 0.0);
                color = float4(history.rgb * cloudReconstructHistory.x, history.a);
                secondary = float4(historyClosest.rgb * cloudReconstructHistory.x, historyClosest.a);
                [branch] if (!gather && min(newDepth.x, historyDepthValue.x) < VolumetricCloudReconstructMaxDepthKm) {
                    // 앞의 옅은 구름이 걷히는 것처럼 밝기가 함께 바뀌면, 추적한 자리만 새 값이 되어 네 픽셀 간격의
                    // 점이 남는다. 같은 자리의 평균이 바뀐 만큼 history를 옮긴다(44.5g절 VC8c 15). 가까운 구름은
                    // 아래에서 이웃 범위로 자르고, 새 표본을 조금씩만 섞어 옮긴 무늬가 프레임마다 커지므로 옮기지 않는다(17).
                    const VolumetricCloudReconstructShift shift =
                        VolumetricCloudReconstructGatherShift(pixel, tracePixel, historyUv, newDepth);
                    if (IsFiniteValue(color) && IsFiniteValue(secondary)) {
                        color = VolumetricCloudReconstructApplyShift(color, shift.color);
                        secondary = VolumetricCloudReconstructApplyShift(secondary, shift.closest);
                    }
                }

                // clamp는 유한하지 않은 값을 숨기므로, 자르는 쪽도 아래 유한 검사에 걸리게 유한할 때만 자른다.
                if (gather && IsFiniteValue(color) && IsFiniteValue(secondary)) {
                    color = clamp(color, gathered.low, gathered.high);
                    secondary = clamp(secondary, gathered.lowClosest, gathered.highClosest);
                }

                depth = historyDepthValue;
                if (traced) {
                    color = lerp(color, newColor, VolumetricCloudReconstructNearSampleWeight);
                    secondary = lerp(secondary, newSecondary, VolumetricCloudReconstructNearSampleWeight);
                    depth = newDepth;
                }
            }

            // 유한하지 않으면 구름 없음에 가까운 값이다(UE :490–497).
            if (!(IsFiniteValue(color) && IsFiniteValue(secondary) && IsFiniteValue(depth.xy))) {
                color = float4(0.0, 0.0, 0.0, 1.0);
                secondary = float4(0.0, 0.0, 0.0, 1.0);
                depth = VolumetricCloudReconstructFallbackDepthKm.xxxx;
            }
        }
    }

    outColor = color;
    outSecondary = secondary;
    outDepth = depth;
}

// Mode 2 판(44.5g절 VC8e1 — UE :338–373): 재구성 픽셀 r의 추적 텍셀은 r ÷ 4다. history가 있으면 막 추적한
// 자리(하위 자리 = 오프셋)는 추적 텍셀 Load, 아니고 직전 UV가 유효하면 history bilinear(색은 노출 보정), 아니면
// 추적 bilinear를 화면 UV + (−(o − 1.5)) 재구성 텍셀에서 읽는다(막 추적한 픽셀이 텍셀 중심에 오게). history가
// 없으면 화면 UV의 추적 bilinear다. 이웃 찾기·상자 제약·유한 검사·깊이 Fixup은 없고 1/2 깊이를 읽지 않는다(UE와
// 같다).
void VolumetricCloudReconstructShadeFull(float4 svPosition, out float4 outColor, out float2 outDepth) {
    // FXC는 이른 return 경로의 out 인자를 미초기화로 보므로(X4000) 먼저 채운다.
    outColor = float4(0.0, 0.0, 0.0, 0.0);
    outDepth = float2(0.0, 0.0);
    const float2 screenUv = svPosition.xy * cloudReconstructSize.zw;
    float2 traceUv = screenUv;
    if (cloudReconstructControl.z != 0u) {
        const uint downsample = cloudTraceLayout.z;
        const uint2 pixel = uint2(svPosition.xy);
        const uint2 tracePixel = pixel / downsample;
        const uint2 sub = pixel - tracePixel * downsample;
        const uint2 offset = cloudReconstructControl.xy;
        const int3 traceTexel = int3(VolumetricCloudReconstructTraceCoord(int2(tracePixel)), 0);
        if (sub.x == offset.x && sub.y == offset.y) {
            outColor = traceColor.Load(traceTexel);
            outDepth = traceDepth.Load(traceTexel).xy;
            return;
        }

        const float2 screenPosition = float2(screenUv.x * 2.0 - 1.0, 1.0 - screenUv.y * 2.0);
        float2 previousUv;
        if (VolumetricCloudReconstructPreviousUv(screenPosition, traceDepth.Load(traceTexel).x, previousUv)) {
            const float2 historyUv = VolumetricCloudReconstructHistoryUv(previousUv);
            const float4 history = historyColor.SampleLevel(historyColorSampler, historyUv, 0.0);
            outColor = float4(history.rgb * cloudReconstructHistory.x, history.a);
            outDepth = historyDepth.SampleLevel(historyDepthSampler, historyUv, 0.0).xy;
            return;
        }

        const float center = (float(downsample) - 1.0) * 0.5;
        traceUv = screenUv - (float2(offset) - center) * cloudReconstructSize.zw;
    }

    traceUv = VolumetricCloudReconstructTraceUv(traceUv);
    outColor = traceColor.SampleLevel(traceColorSampler, traceUv, 0.0);
    outDepth = traceDepth.SampleLevel(traceDepthSampler, traceUv, 0.0).xy;
}

#endif
