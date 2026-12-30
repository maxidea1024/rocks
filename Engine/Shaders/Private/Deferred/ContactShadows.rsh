// contact shadow다(Docs/Design/Renderer 34.2절 RS10e·RS10f — UE ScreenSpaceShadowRayCast.ush
// CastScreenSpaceShadowRay 고전 갈래, DeferredLightingCommon.ush ShadowRayCast·ApplyContactShadowWithShadowTerms,
// DeferredShadingCommon.ush CastContactShadow). Deferred 조명 PS(Deferred/DeferredLighting.rsf)와 contact shadow를 켠
// 반투명 머티리얼의 반투명 pass(BasePass/TranslucentPass.rsf — DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS, UE
// MATERIAL_CONTACT_SHADOWS)만 DIRECT_LIGHTING_CONTACT_SHADOWS 1로 켜고 Lighting/DirectLighting.rsh가 include한다(그
// 파일의 Subsurface 밀도 상수를 쓴다). include하기 전에 View 상수,
// 장치 깊이·GBuffer A·B 텍스처 이름(CONTACT_SHADOW_DEPTH·CONTACT_SHADOW_GBUFFER_A·CONTACT_SHADOW_GBUFFER_B)과 직교
// 여부 식 CONTACT_SHADOW_ORTHOGRAPHIC()을 둔다. 표본은 모두 Load다(UE point clamp 샘플러 — texel은 버퍼 픽셀
// 좌표의 floor를 버퍼 가장자리로 자른다). CPU 짝은 Renderer/ContactShadows.cpp다.
#pragma once

#include "/Engine/Shared/ViewFlagDefinitions.h"

#if !defined(CONTACT_SHADOW_DEPTH) || !defined(CONTACT_SHADOW_GBUFFER_A) || !defined(CONTACT_SHADOW_GBUFFER_B) || \
    !defined(CONTACT_SHADOW_ORTHOGRAPHIC)
#error "CONTACT_SHADOW_DEPTH, CONTACT_SHADOW_GBUFFER_A, CONTACT_SHADOW_GBUFFER_B and CONTACT_SHADOW_ORTHOGRAPHIC must be defined"
#endif

#ifndef DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS
#define DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS 0
#endif

#include "/Engine/Private/Common/DeviceDepthSlope.rsh"
#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Lighting/ScreenRayNoise.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

// 추적 step 수(UE 8)와 비교 허용 배율(UE ShadowRayCast CompareToleranceScale 2 — moire 완화)이다.
static const uint ContactShadowSteps = 8u;
static const float ContactShadowCompareToleranceScale = 2.0;
// 읽은 깊이가 시작 면보다 앞이라고 볼 최소 차이다(비교 허용에 곱한다 — UE에는 없다, 아래 추적 함수).
static const float ContactShadowSelfPlaneScale = 0.05;
// 동적 그림자가 없는 광원의 Hair 묵시 길이(화면 배율 곱)와 Eye 길이(world cm — 눈꺼풀·속눈썹)다.
static const float ContactShadowHairScreenLength = 0.2;
static const float ContactShadowEyeWorldLength = 0.5;
// contact shadow를 켠 반투명 머티리얼의 길이(화면 배율 곱 — UE MATERIAL_CONTACT_SHADOWS, 모든 광원)다.
static const float ContactShadowMaterialScreenLength = 0.2;
// GBuffer A.a 2 bit 해독 배율(UE CastContactShadow — bit 0이 시전)이다.
static const float ContactShadowPerObjectScale = 3.999;

// ndc xy(위가 +y)가 가리키는 버퍼 픽셀 좌표와 그 texel이다(UE ScreenPositionScaleBias UV의 point 표본 — view 사각형 원점 + view
// UV × view 크기).
float2 ContactShadowPixel(float2 ndc) {
    return viewRectMin + float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * renderSize;
}

int2 ContactShadowTexel(float2 pixel) {
    uint width = 0u;
    uint height = 0u;
    CONTACT_SHADOW_DEPTH.GetDimensions(width, height);
    return clamp(int2(floor(pixel)), int2(0, 0), int2(width, height) - int2(1, 1));
}

// 맞은 texel 표면이 contact shadow를 드리우는가다(UE CastContactShadow — A.a bit 0이고 Eye가 아님).
bool ContactShadowHitCasts(int2 texel) {
    const float perObject = CONTACT_SHADOW_GBUFFER_A.Load(int3(texel, 0)).w;
    const uint shadingModel = DecodeGBufferShadingModel(CONTACT_SHADOW_GBUFFER_B.Load(int3(texel, 0)).w);
    return (((uint)(perObject * ContactShadowPerObjectScale)) & 1u) != 0u && shadingModel != ShadingModelEye;
}

// 시작 면의 한 축 기울기다. 두 이웃보다 모두 앞에 있는 texel(풀잎이나 철사처럼 한 픽셀 폭인 물체)은 이웃으로 면을
// 알 수 없으므로 화면과 나란한 면(0)으로 본다.
float ContactShadowStartSlope(int2 texel, int2 axis, float startDepth) {
    const float2 deltas = DeviceDepthDeltas(CONTACT_SHADOW_DEPTH, texel, axis, startDepth);
    if (deltas.x > 0.0 && deltas.y < 0.0) {
        return 0.0;
    }

    return abs(deltas.y) < abs(deltas.x) ? deltas.y : deltas.x;
}

// 45도 깊이다: 화면에서 한 texel 옆으로 갈 때 view 깊이도 같은 거리만큼 바뀌는 면의 device Z 차이(축마다)다.
float2 ContactShadowDiagonalDepth(float deviceZ) {
    return abs(viewToClip[2][2] - deviceZ * viewToClip[2][3]) * 2.0 /
           (abs(float2(viewToClip[0][0], viewToClip[1][1])) * renderSize);
}

// 맞은 texel의 중심에서 offset(texel, ±0.5) 떨어진 자리까지 한 축의 깊이 변화다. 두 이웃과의 차이가 limit 안에서
// 같으면 한 면이 꺾인 것으로 보고 실제 깊이보다 앞이 되지 않는 값을, 아니면 가까운 이웃의 기울기를 쓴다. 양옆보다
// 모두 앞에 있는 texel은 한 픽셀 폭의 물체일 수 있어 옮기지 않는다(34.2절 "맞은 면").
float ContactShadowSurfaceDelta(int2 texel, int2 axis, float centerDepth, float offset, float limit) {
    const float2 deltas = DeviceDepthDeltas(CONTACT_SHADOW_DEPTH, texel, axis, centerDepth);
    if (deltas.x > 0.0 && deltas.y < 0.0) {
        return 0.0;
    }

    if (abs(deltas.y - deltas.x) <= limit) {
        return min(offset * deltas.x, offset * deltas.y);
    }

    return offset * (abs(deltas.y) < abs(deltas.x) ? deltas.y : deltas.x);
}

// 빛이 표면을 뚫고 지나는 모델인가다(조명이 뒤에서 온 빛을 쓴다).
bool ContactShadowTransmits(uint shadingModel) {
    return ShadingModelUsesSubsurfaceShadow(shadingModel) || shadingModel == ShadingModelSubsurfaceProfile;
}

// 화면 ray 하나의 맞은 거리다(UE CastScreenSpaceShadowRay 고전 갈래 — 못 맞으면·화면 밖이면 음수). P는 translated
// world, L은 광원 쪽 단위 벡터, rayLength는 cm, dither는 [0, 1) 잡음이다. 맞은 texel을 hitTexel에 쓴다.
//
// UE와 다른 점(34.2절): 시작 표면의 평면보다 앞에 있는 깊이만 가림으로 친다. 깊이는 texel 중심의 값인데 광선은 그
// texel의 아무 데나 지나므로, 비스듬히 본 평면에서는 최대 반 texel만큼의 깊이 차이가 광선이 면에서 뜬 높이보다 크다.
// UE의 식은 그때 평평한 면 전체를 자기 그림자로 검게 칠한다. 오목하게 만나는 옆 면은 시작 면보다 앞에 있으므로, 맞은
// 면의 깊이도 광선이 지나는 자리로 옮겨 견주고 시작 면 뒤로 들어가는 광선은 45도보다 가파르게 솟은 것만 본다.
// 검사하지 않는 곳은 둘이다. 빛이 뚫고 지나는 모델(transmits)은 광선이 면 뒤로 들어갈 때 자기 몸에 맞은 거리로 투과를
// 줄이므로 UE의 식을 그대로 쓴다. 반투명 머티리얼의 표면은 깊이 버퍼에 없어 자기에게 맞을 일이 없다.
float ContactShadowRayCast(float3 P, float3 L, float rayLength, float dither, bool hairNoShadowLight, bool transmits,
                           out int2 hitTexel) {
    hitTexel = int2(0, 0);
    const float4 rayStartClip = mul(float4(P, 1.0), translatedWorldToClip);
    const float4 rayDirClip = mul(float4(L * rayLength, 0.0), translatedWorldToClip);
    const float4 rayEndClip = rayStartClip + rayDirClip;
    const float3 rayStart = rayStartClip.xyz / rayStartClip.w;
    const float3 rayEnd = rayEndClip.xyz / rayEndClip.w;
    const float3 rayStep = rayEnd - rayStart;
    const float4 rayDepthClip = rayStartClip + mul(float4(0.0, 0.0, rayLength, 0.0), viewToClip);
    const float3 rayDepth = rayDepthClip.xyz / rayDepthClip.w;
    const float stepOffset = dither - 0.5;
    const float stepSize = 1.0 / float(ContactShadowSteps);
    const float compareTolerance = abs(rayDepth.z - rayStart.z) * stepSize * ContactShadowCompareToleranceScale;
    const int2 startTexel = ContactShadowTexel(ContactShadowPixel(rayStart.xy));
    const float startDepth = CONTACT_SHADOW_DEPTH.Load(int3(startTexel, 0));
#if !DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS
    const float2 startSlope = float2(ContactShadowStartSlope(startTexel, int2(1, 0), startDepth),
                                     ContactShadowStartSlope(startTexel, int2(0, 1), startDepth));
    // 광선이 시작 면 뒤로 들어가는가다(나란하면 아니다. ndc y는 위가 +, texel y는 아래가 +).
    const float2 rayTexels = rayStep.xy * float2(0.5, -0.5) * renderSize;
    const bool entersStartPlane = rayStep.z < dot(rayTexels, startSlope);
    const bool testsSurfaces = !transmits || !entersStartPlane;
    const float2 enteringRise = entersStartPlane ? ContactShadowDiagonalDepth(startDepth) : float2(0.0, 0.0);
#endif
    float sampleTime = stepOffset * stepSize + stepSize;
    float hitDistance = -1.0;
    // 첫 맞음에서 끝난다(UE return — 펼친 반복이라 표지로 막는다).
    bool ended = false;
    [unroll] for (uint step = 0u; step < ContactShadowSteps; ++step) {
        const float3 samplePos = rayStart + rayStep * sampleTime;
        const float2 samplePixel = ContactShadowPixel(samplePos.xy);
        const int2 texel = ContactShadowTexel(samplePixel);
        const float sampleDepth = CONTACT_SHADOW_DEPTH.Load(int3(texel, 0));
        // 시작 픽셀 자기 교차를 정확 비교로 피한다(point 표본 깊이 — 그림자 없는 광원의 Hair는 예외, UE).
        if (!ended && (sampleDepth != startDepth || hairNoShadowLight)) {
            const float depthDiff = samplePos.z - sampleDepth;
            bool blocked = abs(depthDiff + compareTolerance) < compareTolerance;
#if !DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS
            if (testsSurfaces) {
                const float2 texelOffset = float2(texel - startTexel);
                const float startPlane = startDepth + dot(texelOffset, startSlope);
                const float minimumRise =
                    max(compareTolerance * ContactShadowSelfPlaneScale, length(texelOffset * enteringRise));
                blocked = blocked && sampleDepth - startPlane > minimumRise;
                [branch] if (blocked) {
                    const float2 offset = clamp(samplePixel - float2(texel) - 0.5, -0.5, 0.5);
                    const float2 limit = max(compareTolerance, ContactShadowDiagonalDepth(sampleDepth));
                    const float surfaceDepth =
                        sampleDepth +
                        ContactShadowSurfaceDelta(texel, int2(1, 0), sampleDepth, offset.x, limit.x) +
                        ContactShadowSurfaceDelta(texel, int2(0, 1), sampleDepth, offset.y, limit.y);
                    blocked = samplePos.z < surfaceDepth;
                }
            }
#endif
            if (blocked) {
                ended = true;
                hitTexel = texel;
                // 화면 밖이면 −1(UE NDC [−1, 1] 검사)이다.
                const bool onScreen =
                    -1.0 < samplePos.x && samplePos.x < 1.0 && -1.0 < samplePos.y && samplePos.y < 1.0;
                hitDistance = onScreen ? rayLength * sampleTime : -1.0;
            }
        }

        sampleTime += stepSize;
    }

    return hitDistance;
}

// 광원 하나의 contact shadow 가림이다(0이면 없음 — UE ApplyContactShadowWithShadowTerms의 ContactShadowOcclusion, 호출자가
// SurfaceShadow·TransmissionShadow에 1 − 가림을 곱한다). lengthField는 광원 데이터 칸 9 x(WS면 음수), eligible은 UE가
// clustered 묶음에서 빼는 광원(칸 9 w)이다. castsShadows는 구운 그림자까지 포함한 그림자(UE ShadowedBits != 0),
// castsDynamicShadows는 동적 그림자(UE ShadowedBits > 1)다. opacity는 GBuffer D a(UE
// ContactShadowOpacity), viewDepth는 장면 깊이다. 머티리얼 규칙(DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS — 34.2절
// RS10f)은 평가 대상 표지를 보지 않고(UE forward 경로는 광원별 pass 구분이 없다) Deferred view(VIEW_FLAG_DEFERRED —
// UE !FORWARD_SHADING)에서만 모든 광원을 0.2 × 화면 배율로 추적한다.
float ContactShadowOcclusion(float lengthField, float castingIntensity, float nonCastingIntensity, bool eligible,
                             bool castsShadows, bool castsDynamicShadows, uint shadingModel, float opacity, float3 P,
                             float3 L, float viewDepth, float4 svPosition) {
#if DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS
    if ((viewFlags & VIEW_FLAG_DEFERRED) == 0u) {
        return 0.0;
    }
#else
    if (!eligible) {
        return 0.0;
    }
#endif

    // UE GetScreenRayLengthMultiplierForProjectionType(SceneDepth).y — 원근은 tan(반 FOV y) × 깊이, 직교는 1이다.
    const float screenScale = CONTACT_SHADOW_ORTHOGRAPHIC() ? 1.0 : clipToView[1][1] * viewDepth;
    float rayLength = 0.0;
    if (castsDynamicShadows && lengthField != 0.0) {
        rayLength = lengthField < 0.0 ? -lengthField : lengthField * screenScale;
    }

    if (!castsDynamicShadows && shadingModel == ShadingModelHair) {
        rayLength = ContactShadowHairScreenLength * screenScale;
    }

    if (shadingModel == ShadingModelEye) {
        rayLength = ContactShadowEyeWorldLength;
    }

#if DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS
    rayLength = ContactShadowMaterialScreenLength * screenScale;
#endif

    float occlusion = 0.0;
    [branch] if (rayLength > 0.0) {
        const bool hairNoShadowLight = shadingModel == ShadingModelHair && !castsShadows;
        const float dither = ScreenRayInterleavedGradientNoise(svPosition.xy, frameIndexMod8);
        int2 hitTexel;
        const float hitDistance = ContactShadowRayCast(P, L, rayLength, dither, hairNoShadowLight,
                                                       ContactShadowTransmits(shadingModel), hitTexel);
        if (hitDistance > 0.0) {
            occlusion = ContactShadowHitCasts(hitTexel) ? castingIntensity : nonCastingIntensity;
            // Subsurface 근사 감쇠다(UE SubsurfaceDensityFromOpacity — 상수는 DirectLighting.rsh. Hair·Eye·
            // SubsurfaceProfile은 첫 맞음을 가림으로 본다, Rocks에 PreintegratedSkin은 없다).
            if (occlusion > 0.0 &&
                (shadingModel == ShadingModelSubsurface || shadingModel == ShadingModelTwoSidedFoliage)) {
                const float density = -SubsurfaceDensityScale * log(1.0 - min(opacity, SubsurfaceMaxOpacity));
                occlusion *= 1.0 - saturate(exp(-density * hitDistance));
            }
        }
    }

    return occlusion;
}
