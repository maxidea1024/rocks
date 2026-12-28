// closure 여럿을 낸 머티리얼의 forward 조명이다(Docs/Design/LayeredSurface 10.2절 LS3 — UE SubstrateForwardLighting.ush).
// Forward+ 불투명 pass와 투명 pass가 보이는 closure를 돌며 직접광·하늘·반사를 평가하고 closure 무게로 더한다. 생성
// 머티리얼 원문과 Lighting/ForwardLighting.rsh 뒤에 넣고, pass는 그 앞에서 MATERIAL_PASS_LAYERED_SURFACE와
// MATERIAL_PASS_LAYERED_LIGHTING을 1로 정의한다.
//
// pass가 고르는 항이다:
//   LAYERED_FORWARD_DIRECT_LIGHTING    closure마다의 직접광(기본 1). 조명 볼륨·정점 조명을 쓰는 반투명은 0이고, 그
//                                      빛은 pass가 result.diffuseColor에 한 번 곱한다(LSD28).
//   LAYERED_FORWARD_SPECULAR           환경 반사(기본 1).
//   LAYERED_FORWARD_SCREEN_INDIRECT    화면 간접 확산광(기본 0 — 불투명만 1).
//   LAYERED_FORWARD_STATIC_LIGHTING    구운 조명(기본 0). 정적 조명 정책이 있는 pass는 1로 정의하고, 그 앞에서
//                                      FORWARD_STATIC_LIGHTING_MARKS와 BasePass/BasePassStaticLighting.rsh를 준비한다.
//                                      input.staticLighting과 input.staticShadows를 pass가 채운다.
//
// 사용 예:
//   LayeredMaterialClosures closures = EvaluateForwardClosures(inputs);
//   LayeredForwardInput input = MakeLayeredForwardInput(inputs);
//   const LayeredForwardResult lit = EvaluateLayeredForwardLighting(closures, input);
//   sceneColor.rgb = (lit.emissive + lit.light) * preExposure;
#pragma once

#include "/Engine/Private/Layered/LayeredClosurePlacement.rsh"
#include "/Engine/Private/Layered/LayeredSlabIndirect.rsh"
#include "/Engine/Private/Layered/LayeredSlabParameters.rsh"

#ifndef LAYERED_FORWARD_DIRECT_LIGHTING
#define LAYERED_FORWARD_DIRECT_LIGHTING 1
#endif
#ifndef LAYERED_FORWARD_SPECULAR
#define LAYERED_FORWARD_SPECULAR 1
#endif
#ifndef LAYERED_FORWARD_SCREEN_INDIRECT
#define LAYERED_FORWARD_SCREEN_INDIRECT 0
#endif
#ifndef LAYERED_FORWARD_STATIC_LIGHTING
#define LAYERED_FORWARD_STATIC_LIGHTING 0
#endif

struct LayeredForwardInput {
    // 셰이딩 위치(카메라 상대 world — PDO를 옮긴 위치)다.
    float3 position;
    float3 cameraVector;
    float4 svPosition;
    // 접선 공간 법선 머티리얼의 양면 부호다(아니면 1).
    float normalSign;
    // 대표 directional 광원의 구름 그림자다(없으면 1).
    float cloudShadow;
    // 화면 AO다(반투명은 1).
    float screenAo;
    // 화면 반사다(rgb는 노출을 뺀 값, a는 환경을 가리는 비율). 맨 위 closure의 첫 lobe만 받는다.
    float4 ssr;
#if LAYERED_FORWARD_STATIC_LIGHTING
    // 이 화소의 구운 조명 표본이다. closure마다 자기 법선으로 푼다.
    StaticLightingSample staticLighting;
    // 구운 그림자 채널 넷이다(SampleStaticShadows). 직접광을 하지 않는 pass는 1로 둔다.
    float4 staticShadows;
#endif
};

struct LayeredForwardResult {
    // 노출 전의 빛과 발광이다. 둘 다 closure 무게를 곱했다.
    float3 light;
    float3 emissive;
    // 보기 모드를 적용한 확산색과, 적용하지 않은 확산색·F0의 무게 합이다. 뒤의 둘은 Unlit 보기 모드가 쓴다.
    float3 diffuseColor;
    float3 albedo;
    float3 f0;
    // 표면 전체의 coverage와, 덮인 부분이 시선 방향으로 통과시키는 비율이다.
    float coverage;
    float3 transmittance;
};

LayeredMaterialClosures EvaluateForwardClosures(MaterialInputs inputs) {
    LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
    closures.ambientOcclusion = 1.0;
    EvaluateMaterialLayeredClosures(inputs, closures);
    return closures;
}

LayeredForwardInput MakeLayeredForwardInput(MaterialInputs inputs) {
    LayeredForwardInput input;
    input.position = inputs.translatedWorldPosition;
    input.cameraVector = inputs.cameraVector;
    input.svPosition = inputs.svPosition;
#if MATERIAL_TANGENT_SPACE_NORMAL
    input.normalSign = inputs.twoSidedSign;
#else
    input.normalSign = 1.0;
#endif
    input.cloudShadow = 1.0;
    input.screenAo = 1.0;
    input.ssr = float4(0.0, 0.0, 0.0, 0.0);
#if LAYERED_FORWARD_STATIC_LIGHTING
    input.staticLighting = (StaticLightingSample)0;
    input.staticShadows = float4(1.0, 1.0, 1.0, 1.0);
#endif
    return input;
}

PlacedLayeredClosures PlaceForwardClosures(LayeredMaterialClosures closures, LayeredForwardInput input) {
    LayeredClosureFrame frame;
    frame.cameraVector = input.cameraVector;
    frame.normalSign = input.normalSign;
    frame.mirror = viewMode == ViewModeReflections;
    return PlaceLayeredClosures(closures, frame);
}

// 맨 위에서 보이는 거칠기다(화면 반사 하나가 쓴다).
float LayeredForwardTopRoughness(PlacedLayeredClosures placed) {
    float roughness = 0.0;
    float weight = 0.0;
    [unroll]
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        roughness += LayeredTopRoughness(placed.slabs[index]) * placed.topWeights[index];
        weight += placed.topWeights[index];
    }

    return saturate(roughness / max(weight, LayeredEpsilon));
}

// 반사 capture를 찍는 view는 closure를 거친 확산으로 바꾼다(ForwardShadingParameters와 같은 규칙).
void ApplyCaptureFaceToSlab(inout LayeredSlab slab) {
    if (reflectionCaptureParameters.x != 0u) {
        slab.diffuseAlbedo += ForwardFullyRoughDiffuseScale * LayeredGlintMean(slab) * slab.f0;
        slab.f0 = float3(0.0, 0.0, 0.0);
        slab.roughness = 1.0;
        slab.state &= ~(LayeredStateHaze | LayeredStateAnisotropy | LayeredStateGlint | LayeredStateSpecularProfile);
        slab.simpleClearCoat = false;
        slab.hazeWeight = 0.0;
    }
}

#if LAYERED_FORWARD_SPECULAR
// GGX lobe와 흐린 광택의 환경 반사다. ao는 재질 AO, indirectIrradiance는 반사 capture와 섞는 간접 조도(Renderer 30.6.8절)다.
// 두 lobe를 한 반복으로 평가한다(FXC는 호출 자리마다 합성을 펼친다).
float3 LayeredForwardSpecular(ShadingParameters shading, LayeredForwardInput input, float3 normal, float ao,
                              float indirectIrradiance, float viewDepth) {
    const LayeredSlab slab = shading.slab;
    const float3 f90 = LayeredSlabF90(slab);
    const float NoV = saturate(dot(normal, input.cameraVector));
    const float hazeWeight = LayeredHazeShare(slab);
    const bool topLayer = HasLayeredState(slab.state, LayeredStateTopLayer);
    const float3 occlusion = input.screenAo * AmbientOcclusionMultiBounce(shading.f0, ao);
    float3 specular = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint lobe = 0u; lobe < (hazeWeight > 0.0 ? 2u : 1u); ++lobe) {
        const bool haze = lobe == 1u;
        const float roughness = haze ? max(slab.hazeRoughness, MinimumGgxRoughness) : shading.roughness;
        float3 lobeNormal = normal;
        if (!haze && HasLayeredState(slab.state, LayeredStateAnisotropy)) {
            lobeNormal =
                LayeredAnisotropicNormal(normal, shading.tangent, input.cameraVector, roughness, slab.anisotropy);
        }

        const float3 reflection = 2.0 * dot(input.cameraVector, lobeNormal) * lobeNormal - input.cameraVector;
        const float4 screen = topLayer && !haze ? input.ssr * (1.0 - hazeWeight) : float4(0.0, 0.0, 0.0, 0.0);
        const float3 environment = ForwardReflectionEnvironment(input.position, reflection, roughness, 1.0,
                                                                indirectIrradiance, input.svPosition, viewDepth,
                                                                topLayer && !haze);
        const float3 radiance = environment * ((1.0 - screen.a) * occlusion) + screen.rgb;
        const float2 ab = EnvironmentBrdfApprox(NoV, roughness);
        specular += radiance * (shading.f0 * ab.x + f90 * ab.y) * (haze ? hazeWeight : 1.0 - hazeWeight) *
                    LayeredSpecularProfileEnvironment(slab, NoV, roughness);
    }

    return specular * LayeredGlintMean(slab);
}
#endif

// closure 하나의 하늘·반사 환경이다(closure 무게를 곱하기 전).
LightingSplit LayeredForwardSky(ShadingParameters shading, LayeredForwardInput input, float3 normal, float ao,
                                float viewDepth) {
    const LayeredSlab slab = shading.slab;
    const float NoV = saturate(dot(normal, input.cameraVector));
    const bool bakedSky = shading.hasBakedSkyDiffuse;
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
#if (MATERIAL_LAYERED_SHADING_MODELS & (1 << SHADINGMODEL_CLEAR_COAT)) != 0
    if (shading.shadingModel == ShadingModelClearCoat) {
        const bool topLayer = HasLayeredState(slab.state, LayeredStateTopLayer);
        const float4 ssr = topLayer ? input.ssr : float4(0.0, 0.0, 0.0, 0.0);
        result = ForwardSkyLightingSurface(shading, normal, input.cameraVector, shading.roughness, ao, input.screenAo,
                                           input.position, input.svPosition, viewDepth, true, ssr, topLayer);
        result.specular *= LayeredSpecularProfileClearCoat(slab, NoV);
    } else
#endif
    {
        const float3 skyIrradiance = ForwardSkyIrradiance(normal, bakedSky, input.svPosition, viewDepth);
        result.diffuse = skyIrradiance * LayeredIndirectDiffuseColor(shading, slab, NoV);
        if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
            result.diffuse +=
                ForwardSkyIrradiance(-normal, bakedSky, input.svPosition, viewDepth) * shading.subsurfaceColor;
        }

        result.diffuse *= input.screenAo * AmbientOcclusionMultiBounce(shading.diffuseColor, ao);
#if LAYERED_FORWARD_SPECULAR
        const float indirectIrradiance =
            (shading.indirectIrradiance + Luminance(skyIrradiance)) * input.screenAo;
        result.specular = LayeredForwardSpecular(shading, input, normal, ao, indirectIrradiance, viewDepth);
#endif
    }

#if !LAYERED_FORWARD_SPECULAR
    result.specular = float3(0.0, 0.0, 0.0);
#endif
    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const float below = LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
        // fuzz의 환경광은 방향성이 약해 확산 SH로 받는다.
        const float3 fuzz = ForwardSkyIrradiance(normal, bakedSky, input.svPosition, viewDepth) * slab.fuzzColor *
                            (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
        result.diffuse = result.diffuse * below + min(ao, input.screenAo) * fuzz;
        result.specular *= below;
    }

    return result;
}

#if LAYERED_FORWARD_STATIC_LIGHTING
// closure 하나가 구운 조명에서 받는 확산이다(closure 무게를 곱하기 전 — Renderer 30.6.5·30.7.6절의 식). baked는 확산이 보는
// 법선으로 푼 값이다. fuzz는 하늘과 같이 closure 법선의 확산 조도를 받고, 그만큼 아래 확산을 줄인다.
float3 LayeredForwardStaticDiffuse(ShadingParameters shading, LayeredForwardInput input, LightmapLighting baked,
                                   float3 normal, float ao) {
    const LayeredSlab slab = shading.slab;
    const float NoV = saturate(dot(normal, input.cameraVector));
    float3 diffuse = baked.diffuse * LayeredIndirectDiffuseColor(shading, slab, NoV);
    if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        diffuse += baked.subsurface * shading.subsurfaceColor;
    }

    diffuse *= input.screenAo * AmbientOcclusionMultiBounce(shading.diffuseColor, ao);
    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const float3 onFuzz = StaticIncomingLighting(input.staticLighting, normal).diffuse;
        const float3 fuzz = onFuzz * slab.fuzzColor * (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
        diffuse = diffuse * LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV) +
                  min(ao, input.screenAo) * fuzz;
    }

    return diffuse;
}
#endif

// 자리를 정한 closure들의 빛을 더한다. ao는 재질 AO다.
LayeredForwardResult ShadeForwardClosures(LayeredMaterialClosures closures, PlacedLayeredClosures placed,
                                          LayeredForwardInput input) {
    LayeredForwardResult result;
    result.light = float3(0.0, 0.0, 0.0);
    result.emissive = float3(0.0, 0.0, 0.0);
    result.diffuseColor = float3(0.0, 0.0, 0.0);
    result.albedo = float3(0.0, 0.0, 0.0);
    result.f0 = float3(0.0, 0.0, 0.0);
    result.coverage = saturate(placed.root.coverage);
    result.transmittance = saturate(placed.root.throughput);
    const float ao = saturate(closures.ambientOcclusion);
    const float viewDepth = mul(float4(input.position, 1.0), translatedWorldToView).z;
    // 조명 코드가 길어 펼치지 않는다.
#if MATERIAL_LAYERED_CLOSURES > 1
    [loop]
#else
    [unroll]
#endif
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        LayeredSlab slab = placed.slabs[index];
        if (any(slab.weight > 0.0)) {
            result.emissive += max(closures.items[index].emissive, 0.0) * slab.weight;
            result.albedo += slab.diffuseAlbedo * slab.weight;
            result.f0 += slab.f0 * slab.weight * LayeredGlintMean(slab);
            if (any(slab.transmittanceAbove < 1.0)) {
                slab.state |= LayeredStateTransmittanceAbove;
            }

            const float occlusion = GBufferAmbientOcclusion(slab.f0, ao);
            ApplyCaptureFaceToSlab(slab);
            const uint basis = LayeredBasisIndex(slab.state);
            const float3 normal = placed.bases.normals[basis];
            ShadingParameters shading = LayeredSlabShadingParameters(slab, normal, placed.bases.tangents[basis]);
#if LAYERED_FORWARD_STATIC_LIGHTING
            ApplyStaticLightingMarks(shading, FORWARD_STATIC_LIGHTING_MARKS);
            shading.staticShadows = input.staticShadows;
            // 반사가 구운 간접 조도를 읽으므로 먼저 푼다(Renderer 30.6.8절).
            const LightmapLighting baked =
                StaticIncomingLighting(input.staticLighting, SkyLightingBottomNormal(shading, normal));
            shading.indirectIrradiance = Luminance(baked.diffuse);
#endif
            result.diffuseColor += shading.diffuseColor * slab.weight;
            float3 light = float3(0.0, 0.0, 0.0);
#if LAYERED_FORWARD_DIRECT_LIGHTING
            // Reflections 보기 모드는 직접광이 없다.
            if (ViewModeDirectLighting()) {
                DirectLightingSurface lit;
                lit.translatedWorldPosition = input.position;
                lit.normal = normal;
                lit.cameraVector = input.cameraVector;
                lit.svPosition = input.svPosition;
                lit.shading = shading;
#if defined(FORWARD_OBJECT_SHADOW_RECEIVER)
                lit.shading.objectShadowReceiver = FORWARD_OBJECT_SHADOW_RECEIVER;
#endif
                lit.ambientOcclusion = 1.0;
                lit.gbufferAmbientOcclusion = occlusion;
#if DIRECT_LIGHTING_CLOUD_SHADOW == 2
                lit.directionalCloudShadow = input.cloudShadow;
#endif
                light += LightingSplitSum(EvaluateDirectLighting(lit));
            }
#endif
            light += LightingSplitSum(LayeredForwardSky(shading, input, normal, ao, viewDepth));
#if LAYERED_FORWARD_SCREEN_INDIRECT
            light += LightingSplitSum(
                LayeredScreenIndirect(shading, normal, input.cameraVector, ao, input.svPosition));
#endif
#if LAYERED_FORWARD_STATIC_LIGHTING
            light += LayeredForwardStaticDiffuse(shading, input, baked, normal, ao);
#endif
            result.light += light * slab.weight;
        }
    }

    return result;
}

LayeredForwardResult EvaluateLayeredForwardLighting(LayeredMaterialClosures closures, LayeredForwardInput input) {
    return ShadeForwardClosures(closures, PlaceForwardClosures(closures, input), input);
}

// Unlit 보기 모드의 색(발광 제외)이다: 확산 + 0.45 · F0.
float3 LayeredForwardUnlitColor(LayeredForwardResult result) {
    return result.albedo + ViewModeUnlitSpecularScale * result.f0;
}
