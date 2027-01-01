// 가상 그림자의 화면 마스크를 만드는 두 CS가 함께 쓰는 화소의 일이다(Docs/Design/VirtualShadows 10.4절, 10.5절): GBuffer에서
// 받는 표면을 풀고, 광선이 떠날 자리를 정하고, 광선의 결과를 조명이 곱할 값으로 바꾼다.
//
// include하기 전에 파라미터 묶음(VirtualShadowMaskParameters)과 View 상수가 있어야 한다.
#pragma once

#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowLocalRays.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowRays.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowReceiver.rsh"

// 광원 하나가 쓰는 잡음의 수와, 잡음마다 텍스처를 옮기는 프레임 수다. 이웃한 프레임의 자리와 겹치지 않게 멀리 옮긴다.
static const uint VirtualShadowNoisePerLight = 6u;
static const uint VirtualShadowNoiseStride = 1021u;
// 화면의 깊이 버퍼를 따라갈 때의 표본 수와, 막혔을 때 물러나는 걸음 수다.
static const uint VirtualShadowScreenSamples = 4u;
static const float VirtualShadowScreenRetreat = 1.5;
// 투과하는 표면의 밀도 = −0.05 × ln(1 − min(opacity, 0.999))이다(Lighting/DirectLighting.rsh와 같다).
static const float VirtualShadowDensityScale = 0.05;
static const float VirtualShadowMaxOpacity = 0.999;
// 불투명도가 0일 때 넓히는 각반지름(radian)이다. 2.5도다.
static const float VirtualShadowTransmissionRadius = 0.0436332313;

// 그림자를 받는 화소다.
struct VirtualShadowMaskPixel {
    // 표면이 있는가다. 거짓이면 다른 값은 뜻이 없다.
    bool valid;
    VirtualShadowReceiver receiver;
    uint shadingModel;
    // 화면의 깊이(cm)다.
    float viewDepth;
    // 막은 물체까지의 거리를 두께로 읽는 표면의 불투명도다. 그 밖의 표면은 음수다.
    float opacity;
};

// 빛이 안으로 들어가는 모델인가다. 화면의 깊이를 따라가지 않고 시작점을 곧바로 민다.
bool VirtualShadowSkipsScreenRay(uint shadingModel) {
    return ShadingModelMeasuresShadowThickness(shadingModel) || shadingModel == ShadingModelSubsurfaceProfile ||
           shadingModel == ShadingModelHair || shadingModel == ShadingModelEye;
}

// D가 없는 화면은 1 × 1 텍스처를 묶는다. 자리를 크기 안으로 자른다.
float LoadVirtualShadowOpacity(int2 pixel) {
    uint width = 0u;
    uint height = 0u;
    uint layers = 0u;
    gbufferD.GetDimensions(width, height, layers);
    return gbufferD.Load(int4(min(pixel, int2(width, height) - 1), int(GBufferCustomDataLayer), 0)).w;
}

// viewPixel은 화면 사각형의 왼쪽 위가 0인 화소다.
VirtualShadowMaskPixel LoadVirtualShadowMaskPixel(uint2 viewPixel) {
    const int2 pixel = int2(viewPixel) + int2(viewRectMin);
    const float depth = sceneDepth.Load(int3(pixel, 0));
    VirtualShadowMaskPixel result;
    result.receiver.packedModel = gbufferB.Load(int3(pixel, 0)).w;
    result.shadingModel = DecodeGBufferShadingModel(result.receiver.packedModel);
    result.valid = depth > 0.0 && result.shadingModel != ShadingModelUnlit;
    const float2 uv = (float2(viewPixel) + 0.5) * invRenderSize;
    const float4 homogeneous =
        mul(float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, max(depth, 1.0e-12), 1.0), clipToTranslatedWorld);
    result.receiver.position = homogeneous.xyz / homogeneous.w;
    result.receiver.normal = normalize(gbufferA.Load(int3(pixel, 0)).xyz * 2.0 - 1.0);
    result.viewDepth = mul(float4(result.receiver.position, 1.0), translatedWorldToView).z;
    // 여러 겹 화소는 불투명도가 겹마다 달라 조명이 투과를 구한다.
    const bool measures = ShadingModelMeasuresShadowThickness(result.shadingModel) &&
                          !IsGBufferLayeredPixel(result.receiver.packedModel);
    result.opacity = measures ? LoadVirtualShadowOpacity(pixel) : -1.0;
    return result;
}

// 광원의 index째 잡음 [0, 1)이다. slot은 그 광원의 마스크 자리, frame은 시간으로 옮기는 수다.
float VirtualShadowNoise(uint2 viewPixel, uint slot, uint index, uint frame) {
    return BlueNoiseScalar(virtualShadowBlueNoise, viewPixel,
                           frame + (slot * VirtualShadowNoisePerLight + index) * VirtualShadowNoiseStride);
}

// 화소의 난수와 광선의 수를 채운다. 시작점은 StartVirtualShadowTrace가 채운다.
VirtualShadowTraceQuery MakeVirtualShadowTrace(uint2 viewPixel, uint slot) {
    const uint frame = VirtualShadowMaskRoot.virtualShadowMaskRun.z;
    VirtualShadowTraceQuery query = (VirtualShadowTraceQuery)0;
    query.lightNoise =
        float2(VirtualShadowNoise(viewPixel, slot, 0u, frame), VirtualShadowNoise(viewPixel, slot, 1u, frame));
    query.texelNoise =
        float2(VirtualShadowNoise(viewPixel, slot, 2u, frame), VirtualShadowNoise(viewPixel, slot, 3u, frame));
    query.stepNoise = VirtualShadowNoise(viewPixel, slot, 4u, frame);
    query.rays = VirtualShadowMaskRoot.virtualShadowMaskRays.x;
    query.samples = VirtualShadowMaskRoot.virtualShadowMaskRays.y;
    return query;
}

// 화면의 깊이 버퍼를 따라 막히지 않고 갈 수 있는 거리(cm)다. 화면의 표면과 그림자 맵의 표면이 어긋난 만큼(LOD의 차이)을
// 건너뛰는 데 쓴다. 막히면 그 앞에서 멈추므로 닿은 그림자가 남는다.
float VirtualShadowScreenReach(float3 position, float3 direction, float reach, float stepNoise) {
    const float4 startClip = mul(float4(position, 1.0), translatedWorldToClip);
    const float4 endClip = mul(float4(position + direction * reach, 1.0), translatedWorldToClip);
    const float3 start = startClip.xyz / startClip.w;
    const float3 across = endClip.xyz / endClip.w - start;
    const float2 scale = float2(0.5, -0.5) * renderSize;
    const float2 startPixel = start.xy * scale + 0.5 * renderSize;
    const int2 last = int2(renderSize) - 1;
    const float startDepth = sceneDepth.Load(int3(clamp(int2(startPixel), int2(0, 0), last) + int2(viewRectMin), 0));
    [loop] for (uint index = 0u; index < VirtualShadowScreenSamples; ++index) {
        const float time = (float(index) + 0.5 + stepNoise) / float(VirtualShadowScreenSamples);
        const float2 place = floor(startPixel + across.xy * scale * time);
        // 이 화면의 사각형 밖은 알 수 없다. 막지 않은 것으로 본다.
        if (all(place >= 0.0) && all(place < renderSize)) {
            const float depth = sceneDepth.Load(int3(int2(place) + int2(viewRectMin), 0));
            // 시작 화소의 표면은 자기 자신이다.
            if (depth != startDepth && start.z + across.z * time < depth) {
                return reach * max(time - VirtualShadowScreenRetreat / float(VirtualShadowScreenSamples), 0.0);
            }
        }
    }

    return reach;
}

// 광선이 떠날 자리와 화소의 값을 채운다. toLight는 빛이 오는 쪽의 단위 벡터다.
void StartVirtualShadowTrace(VirtualShadowMaskPixel pixel, uint firstMap, float3 toLight,
                             inout VirtualShadowTraceQuery query) {
    // 화면의 깊이를 따라가는 거리를 화면 세로 반폭으로 나눈 것이다.
    const float screenRatio = VirtualShadowMaskRoot.virtualShadowMaskScale.y;
    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const float reach =
        screenRatio * 0.5 * renderSize.y * VirtualShadowPixelSizeAt(firstMap, first, pixel.viewDepth);
    query.position = pixel.receiver.position;
    query.surfaceDistance = length(pixel.receiver.position);
    // 가닥의 GBuffer 법선은 가닥의 방향이다.
    query.normal = pixel.shadingModel == ShadingModelHair ? toLight : pixel.receiver.normal;
    query.push = reach;
    query.widenedSinRadius = 0.0;
    if (pixel.opacity >= 0.0) {
        query.widenedSinRadius = sin((1.0 - saturate(pixel.opacity)) * VirtualShadowTransmissionRadius);
    }

    if (!VirtualShadowSkipsScreenRay(pixel.shadingModel)) {
        query.position += query.normal * VirtualShadowNormalPush(firstMap, first, query.surfaceDistance);
        query.push = reach > 0.0 ? VirtualShadowScreenReach(query.position, toLight, reach, query.stepNoise) : 0.0;
    }
}

// 광선의 결과를 조명이 곱할 값으로 바꾼다. sharpen과 fade는 광원 자료의 값이다.
float FinishVirtualShadow(VirtualShadowMaskPixel pixel, VirtualShadowTraceResult traced, float sharpen, float fade) {
    float shadow = saturate((traced.visibility - 0.5) * sharpen + 0.5);
    if (pixel.opacity >= 0.0) {
        // 막은 물체까지의 거리를 표면 안을 지나온 두께로 본다. 제곱은 그림자 atlas와 같다.
        const float density = -VirtualShadowDensityScale * log(1.0 - min(pixel.opacity, VirtualShadowMaxOpacity));
        shadow = lerp(exp(-density * traced.distance), 1.0, shadow);
        shadow *= shadow;
    }

    return lerp(1.0, shadow, fade);
}
