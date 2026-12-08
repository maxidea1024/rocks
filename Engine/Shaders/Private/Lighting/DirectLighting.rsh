// 직접광 공용 함수다(Docs/Design/Renderer 24.5절 RS1d·25.3절 RS2a — Forward+ base pass와 Deferred 조명
// pass가 같은 함수를 부른다). UE ForwardLightingCommon.ush·DeferredLightingCommon.ush
// GetDynamicLightingSplit·GetLocalLightAttenuation, CapsuleLightIntegrate.ush CreateCapsuleIntegrateLight,
// ShadingModels.ush DefaultLitBxDF·SpecularGGX·EnergyNormalization·New_a2, BRDF.ush SphereMaxNoH·D_GGX·
// Vis_SmithJointApprox·F_Schlick, CapsuleLight.ush SphereHorizonCosWrap를 그대로 옮겼다. 그림자 항은 26.7절(RS3c),
// 에너지 보존 항은 UE 기본처럼 끈다. 광원 데이터 배치는 Renderer/LightGrid.h PackForwardLightData와 같다
// (UE도 clustered deferred가 같은 ForwardLightData를 읽는다 — 이름은 그대로 둔다).
//
// include하기 전에 광원 데이터(float4 Buffer — 그림자 view 데이터가 광원들 뒤에 붙는다, 26.7절),
// grid(uint Buffer), 그림자 atlas(Texture2D<float>)·그 짝 샘플러 이름을 정의한다:
//   #define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
//   #define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
//   #define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
//   #define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
//   #define DIRECT_LIGHTING_RECEIVER_BIAS 1   // Deferred 조명만(UE Deferred 수신자 bias — 26.7절)
//   #include "/Engine/Private/Lighting/DirectLighting.rsh"
//
// 사용 예(Deferred 조명 pass — 해독한 GBuffer 표면):
//   DirectLightingSurface lit;
//   lit.translatedWorldPosition = P;
//   lit.normal = gbuffer.normal;
//   lit.cameraVector = V;
//   lit.svPosition = svPosition;
//   lit.shading = MakeShadingParameters(surface);
//   const float3 direct = EvaluateDirectLighting(lit);
#pragma once

#include "/Engine/Private/Shading/DiffuseTerms.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

#ifndef DIRECT_LIGHTING_RECEIVER_BIAS
#define DIRECT_LIGHTING_RECEIVER_BIAS 0
#endif

// 수신자 깊이 상한이다(UE LightSpacePixelDepthForOpaque — clear 1로 남은 atlas 영역은 늘 빛).
static const float ShadowMaxReceiverDepth = 0.99999;

#if !defined(DIRECT_LIGHTING_LIGHT_DATA) || !defined(DIRECT_LIGHTING_LIGHT_GRID) ||                \
    !defined(DIRECT_LIGHTING_SHADOW_ATLAS) || !defined(DIRECT_LIGHTING_SHADOW_SAMPLER)
#error "DIRECT_LIGHTING_* must name the light data, light grid, shadow atlas and its sampler"
#endif

// 광원 데이터의 광원당 float4 수, 종류, 칸 2 w의 channel 배수다(LightGrid.h와 같다).
static const uint ForwardLightFloat4Count = 7u;
// 그림자 view 데이터의 view당 float4 수다(Renderer/ShadowSetup.h ShadowViewFloat4Count — 26.7절).
static const uint ShadowViewFloat4Count = 9u;
static const uint ForwardLightKindPoint = 1u;
static const uint ForwardLightKindDirectional = 0u;
static const uint ForwardLightKindSpot = 2u;
static const uint ForwardLightChannelScale = 4u;
// light grid 셀 머리 uint 수와 넘침 bit다(LightGrid.h와 같다).
static const uint ForwardLightGridHeaderUints = 2u;
static const uint ForwardLightGridOverflowBit = 0x80000000u;
// 프리미티브 lighting channel이다(프리미티브 채널이 생기기 전에는 채널 0 — 24.5절).
static const uint ForwardPrimitiveLightingChannels = 1u;

struct ForwardLight {
    float3 position;
    float invRadius;
    float3 color;
    float falloffExponent;
    float3 direction;
    uint kind;
    uint channels;
    float cosOuterCone;
    float invCosConeDifference;
    float sourceRadius;
    float softSourceRadius;
    float3 tangent;
    float sourceLength;
    float specularScale;
    float diffuseScale;
    // 동적 그림자 광원인가(UE ShadowedBits — 아니면 그림자 항이 표면 AO다, 30.4절 개정 121)다.
    bool castsShadows;
    // 그림자(26.7절): 첫 그림자 view 데이터의 광원 데이터 안 float4 위치·그림자 view 수(0이면 그림자
    // 없음)·해상도 fade alpha·sharpen 배율이다.
    uint shadowFirst;
    uint shadowCount;
    float shadowFade;
    float shadowSharpen;
};

ForwardLight LoadForwardLight(uint index) {
    const uint base = index * ForwardLightFloat4Count;
    const float4 d0 = DIRECT_LIGHTING_LIGHT_DATA[base];
    const float4 d1 = DIRECT_LIGHTING_LIGHT_DATA[base + 1u];
    const float4 d2 = DIRECT_LIGHTING_LIGHT_DATA[base + 2u];
    const float4 d3 = DIRECT_LIGHTING_LIGHT_DATA[base + 3u];
    const float4 d4 = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 d5 = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    ForwardLight light;
    light.position = d0.xyz;
    light.invRadius = d0.w;
    light.color = d1.xyz;
    light.falloffExponent = d1.w;
    light.direction = d2.xyz;
    // 정수 값 float(종류 + 4·channel)다(denormal 묶음이 아니다 — 24.4절).
    const uint kindAndChannels = (uint)(d2.w + 0.5);
    light.kind = kindAndChannels % ForwardLightChannelScale;
    light.channels = kindAndChannels / ForwardLightChannelScale;
    light.cosOuterCone = d3.x;
    light.invCosConeDifference = d3.y;
    light.sourceRadius = d3.z;
    light.softSourceRadius = d3.w;
    light.tangent = d4.xyz;
    light.sourceLength = d4.w;
    light.specularScale = d5.x;
    light.diffuseScale = d5.y;
    light.castsShadows = d5.z > 0.5;
    const float4 d6 = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    light.shadowFirst = (uint)(d6.x + 0.5);
    light.shadowCount = (uint)(d6.y + 0.5);
    light.shadowFade = d6.z;
    light.shadowSharpen = d6.w;
    return light;
}

// UE BxDFContext(등방 몫)다.
struct ForwardBxDFContext {
    float NoV;
    float NoL;
    float VoL;
    float NoH;
    float VoH;
};

// UE Init(Context, N, V, L)이다.
ForwardBxDFContext InitForwardBxDFContext(float3 N, float3 V, float3 L) {
    ForwardBxDFContext context;
    context.NoL = dot(N, L);
    context.NoV = dot(N, V);
    context.VoL = dot(V, L);
    const float invLenH = rsqrt(2.0 + 2.0 * context.VoL);
    context.NoH = saturate((context.NoL + context.NoV) * invLenH);
    context.VoH = saturate(invLenH + invLenH * context.VoL);
    return context;
}

// UE SphereMaxNoH(Newton 한 번 — BRDF.ush:63–137): 구 광원 안에서 NoH가 가장 큰 방향으로 반사 문맥을 옮긴다.
void ForwardSphereMaxNoH(inout ForwardBxDFContext context, float sinAlpha) {
    if (sinAlpha > 0.0) {
        const float cosAlpha = sqrt(1.0 - Pow2(sinAlpha));
        const float RoL = 2.0 * context.NoL * context.NoV - context.VoL;
        if (RoL >= cosAlpha) {
            context.NoH = 1.0;
            context.VoH = abs(context.NoV);
        } else {
            const float rInvLengthT = sinAlpha * rsqrt(1.0 - RoL * RoL);
            float NoTr = rInvLengthT * (context.NoV - RoL * context.NoL);
            float VoTr = rInvLengthT * (2.0 * context.NoV * context.NoV - 1.0 - RoL * context.VoL);
            const float NxLoV = sqrt(saturate(1.0 - Pow2(context.NoL) - Pow2(context.NoV) - Pow2(context.VoL) +
                                              2.0 * context.NoL * context.NoV * context.VoL));
            const float NoBr = rInvLengthT * NxLoV;
            const float VoBr = rInvLengthT * NxLoV * 2.0 * context.NoV;
            const float NoLVTr = context.NoL * cosAlpha + context.NoV + NoTr;
            const float VoLVTr = context.VoL * cosAlpha + 1.0 + VoTr;
            const float p = NoBr * VoLVTr;
            const float q = NoLVTr * VoLVTr;
            const float s = VoBr * NoLVTr;
            const float xNum = q * (-0.5 * p + 0.25 * VoBr * NoLVTr);
            const float xDenom = p * p + s * (s - 2.0 * p) +
                                 NoLVTr * ((context.NoL * cosAlpha + context.NoV) * Pow2(VoLVTr) +
                                           q * (-0.5 * (VoLVTr + context.VoL * cosAlpha) - 0.5));
            const float twoX1 = 2.0 * xNum / (Pow2(xDenom) + Pow2(xNum));
            const float sinTheta = twoX1 * xDenom;
            const float cosTheta = 1.0 - twoX1 * xNum;
            NoTr = cosTheta * NoTr + sinTheta * NoBr;
            VoTr = cosTheta * VoTr + sinTheta * VoBr;
            context.NoL = context.NoL * cosAlpha + NoTr;
            context.VoL = context.VoL * cosAlpha + VoTr;
            const float invLenH = rsqrt(2.0 + 2.0 * context.VoL);
            context.NoH = saturate((context.NoL + context.NoV) * invLenH);
            context.VoH = saturate(invLenH + invLenH * context.VoL);
        }
    }
}

// UE SphereHorizonCosWrap(Hermite 근사 — CapsuleLight.ush:74–104)다.
float ForwardSphereHorizonCosWrap(float NoL, float sinAlphaSqr) {
    const float sinAlpha = sqrt(sinAlphaSqr);
    if (NoL < sinAlpha) {
        NoL = max(NoL, -sinAlpha);
        NoL = Pow2(sinAlpha + NoL) / (4.0 * sinAlpha);
    }

    return NoL;
}

// UE FAreaLight의 구 광원 몫(캡슐 길이 0 — CreateCapsuleIntegrateLight)이다.
struct ForwardAreaLight {
    float falloff;
    float NoL;
    float3 specularL;
    float sphereSinAlpha;
    float sphereSinAlphaSoft;
};

ForwardAreaLight MakeForwardAreaLight(float3 toLight, ForwardLight light, float3 N, float roughness,
                                      bool inverseSquared) {
    // UE GetCapsule: DistBiasSqr 1, 길이 0(캡슐은 RS9).
    const float distSqr = dot(toLight, toLight);
    ForwardAreaLight area;
    area.falloff = rcp(distSqr + 1.0);
    const float3 diffuseL = toLight * rsqrt(distSqr);
    area.NoL = dot(N, diffuseL);
    if (light.sourceRadius > 0.0) {
        const float sinAlphaSqr = saturate(Pow2(light.sourceRadius) * area.falloff);
        area.NoL = ForwardSphereHorizonCosWrap(area.NoL, sinAlphaSqr);
    }

    area.NoL = saturate(area.NoL);
    area.falloff = inverseSquared ? area.falloff : 1.0;
    const float invDist = rsqrt(distSqr);
    area.specularL = toLight * invDist;
    const float a = Pow2(roughness);
    area.sphereSinAlpha = saturate(light.sourceRadius * invDist * (1.0 - a));
    area.sphereSinAlphaSoft = saturate(light.softSourceRadius * invDist);
    return area;
}

// UE New_a2·EnergyNormalization(선 광원 몫 없음 — RS9)이다.
float ForwardEnergyNormalization(inout float a2, float VoH, ForwardAreaLight area) {
    if (area.sphereSinAlphaSoft > 0.0) {
        a2 = saturate(a2 + Pow2(area.sphereSinAlphaSoft) / (VoH * 3.6 + 0.4));
    }

    float energy = 1.0;
    if (area.sphereSinAlpha > 0.0) {
        const float sphereA2 =
            a2 + 0.25 * area.sphereSinAlpha * (3.0 * sqrt(a2) + area.sphereSinAlpha) / (VoH + 0.001);
        energy = a2 / sphereA2;
    }

    return energy;
}

// UE SpecularGGX(등방): D_GGX(a2)·Energy × Vis_SmithJointApprox(a2) × F_Schlick(F90 = saturate(50·F0.g))다.
float3 ForwardSpecularGgx(float roughness, float3 specularColor, ForwardBxDFContext context, ForwardAreaLight area) {
    float a2 = Pow4(roughness);
    const float energy = ForwardEnergyNormalization(a2, context.VoH, area);
    const float d = (context.NoH * a2 - context.NoH) * context.NoH + 1.0;
    const float distribution = a2 / (Pi * d * d) * energy;
    const float a = sqrt(a2);
    const float visibilityV = area.NoL * (context.NoV * (1.0 - a) + a);
    const float visibilityL = context.NoV * (area.NoL * (1.0 - a) + a);
    const float visibility = 0.5 * rcp(visibilityV + visibilityL);
    const float fc = Pow5(1.0 - context.VoH);
    const float3 fresnel = saturate(50.0 * specularColor.g) * fc + (1.0 - fc) * specularColor;
    return (distribution * visibility) * fresnel;
}

// UE DefaultLitBxDF(등방·rough diffuse 없음)의 확산·반사다.
void ForwardDefaultLitBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area,
                           out float3 diffuse, out float3 specular) {
    diffuse = float3(0.0, 0.0, 0.0);
    specular = float3(0.0, 0.0, 0.0);
    if (area.NoL > 0.0) {
        ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
        ForwardSphereMaxNoH(context, area.sphereSinAlpha);
        context.NoV = saturate(abs(context.NoV) + 1e-5);
        const float weight = area.falloff * area.NoL;
        diffuse = DiffuseLambert(shading.diffuseColor) * weight;
        specular = weight * ForwardSpecularGgx(shading.roughness, shading.f0, context, area);
    }
}

// UE CalculateShadowVisibilityTransmittanceFactor(불투명 — ShadowFilteringCommon.ush): 부드러운 전이
// saturate((stored − receiver)·scale + 1).
float4 ShadowTransition(float4 stored, float receiver, float scale) {
    return saturate(stored * scale - (receiver * scale - 1.0));
}

// UE HorizontalPCF5x2(ShadowFilteringCommon.ush:122–141)다.
float2 ShadowHorizontalPcf5x2(float2 fraction, float4 values00, float4 values20, float4 values40) {
    float results0 = values00.w * (1.0 - fraction.x);
    float results1 = values00.x * (1.0 - fraction.x);
    results0 += values00.z;
    results1 += values00.y;
    results0 += values20.w;
    results1 += values20.x;
    results0 += values20.z;
    results1 += values20.y;
    results0 += values40.w;
    results1 += values40.x;
    results0 += values40.z * fraction.x;
    results1 += values40.y * fraction.x;
    return float2(results0, results1);
}

// UE Manual5x5PCF(r.ShadowQuality 기본 5 — 6×6 texel, Gather 아홉, ShadowFilteringCommon.ush:264–)다.
// atlas 크기는 그림자 view 데이터가 준다(GLES는 같은 텍스처에 Gather와 크기 조회를 함께 못 쓴다).
float ShadowManual5x5Pcf(float2 uv, float receiver, float scale, float2 atlasSize) {
    const float2 texelPos = uv * atlasSize.x - 0.5;
    const float2 fraction = frac(texelPos);
    const float2 samplePos = (floor(texelPos) + 1.0) * atlasSize.y;
    const float4 values00 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(-2, -2)), receiver, scale);
    const float4 values20 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(0, -2)), receiver, scale);
    const float4 values40 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(2, -2)), receiver, scale);
    const float2 row0 = ShadowHorizontalPcf5x2(fraction, values00, values20, values40);
    float results = row0.x * (1.0 - fraction.y) + row0.y;
    const float4 values02 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(-2, 0)), receiver, scale);
    const float4 values22 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(0, 0)), receiver, scale);
    const float4 values42 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(2, 0)), receiver, scale);
    const float2 row1 = ShadowHorizontalPcf5x2(fraction, values02, values22, values42);
    results += row1.x + row1.y;
    const float4 values04 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(-2, 2)), receiver, scale);
    const float4 values24 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(0, 2)), receiver, scale);
    const float4 values44 = ShadowTransition(
        DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, samplePos, int2(2, 2)), receiver, scale);
    const float2 row2 = ShadowHorizontalPcf5x2(fraction, values04, values24, values44);
    results += row2.x + row2.y * fraction.y;
    return 0.04 * results;
}

// 그림자 view 하나의 가시도다(1 = 빛 — base는 광원 데이터 안 그 그림자 view 데이터의 float4 위치).
// 배치되지 않은 그림자 view(전이 배율 0)는 1이다. UE ShadowProjectionPixelShader 순서다(26.7절): 수신자
// 깊이 clamp → PCF → sharpen → 과블러 보정 제곱(ApplyPCFOverBlurCorrection) → 해상도 fade. NoL은 Deferred
// 수신자 bias에만 쓴다.
float ShadowViewVisibility(uint base, float3 P, ForwardLight light, float NoL) {
    const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    if (!(parameters.w > 0.0)) {
        return 1.0;
    }

    const float4x4 toClip = float4x4(DIRECT_LIGHTING_LIGHT_DATA[base], DIRECT_LIGHTING_LIGHT_DATA[base + 1u],
                                     DIRECT_LIGHTING_LIGHT_DATA[base + 2u], DIRECT_LIGHTING_LIGHT_DATA[base + 3u]);
    const float4 clip = mul(float4(P, 1.0), toClip);
    // 저장 깊이와 같은 선형 깊이다(directional은 근평면 pancaking과 같게 0 아래는 0).
    const float linearDepth = parameters.x > 0.5 ? max(clip.z, 0.0) : (clip.w - parameters.y) * parameters.z;
    if (!(clip.w > 0.0)) {
        return 1.0;
    }

    const float receiver = min(linearDepth, ShadowMaxReceiverDepth);
    float scale = parameters.w;
#if DIRECT_LIGHTING_RECEIVER_BIAS
    // UE Deferred: TransitionScale × lerp(ProjectionDepthBiasParameters.z, 1, NoL).
    scale *= lerp(DIRECT_LIGHTING_LIGHT_DATA[base + 8u].z, 1.0, NoL);
#endif

    const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 bounds = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    const float2 ndc = clip.xy / clip.w;
    const float2 uv = clamp(float2(ndc.x * mapping.x + mapping.y, ndc.y * mapping.z + mapping.w), bounds.xy, bounds.zw);
    float shadow = ShadowManual5x5Pcf(uv, receiver, scale, DIRECT_LIGHTING_LIGHT_DATA[base + 8u].xy);
    shadow = saturate((shadow - 0.5) * light.shadowSharpen + 0.5);
    shadow = shadow * shadow;
    return lerp(1.0, shadow, light.shadowFade);
}

// 광원의 그림자 가시도다(26.7절). directional은 view 깊이로 단을 고르고 전환 구간은 다음 단과 섞으며(두 단
// 모두 sharpen·제곱·fade를 마친 값 — UE BlendFactor) 마지막 단은 FadePlane부터 1로 사라진다. point는
// 주축으로 면을 고른다(면 순서 −X, +X, −Y, +Y, −Z, +Z).
float ForwardLightShadow(ForwardLight light, float3 P, float viewDepth, float NoL) {
    if (light.shadowCount == 0u) {
        return 1.0;
    }

    float shadow = 1.0;
    if (light.kind == ForwardLightKindDirectional) {
        uint cascade = light.shadowCount;
        for (uint index = 0u; index < light.shadowCount; ++index) {
            const float4 split = DIRECT_LIGHTING_LIGHT_DATA[light.shadowFirst + index * ShadowViewFloat4Count + 7u];
            if (cascade == light.shadowCount && viewDepth < split.y) {
                cascade = index;
            }
        }

        if (cascade == light.shadowCount) {
            return 1.0;
        }

        const uint view = light.shadowFirst + cascade * ShadowViewFloat4Count;
        const float4 split = DIRECT_LIGHTING_LIGHT_DATA[view + 7u];
        shadow = ShadowViewVisibility(view, P, light, NoL);
        const float blend = split.w > 0.0 ? saturate((viewDepth - split.z) / split.w) : 0.0;
        if (blend > 0.0) {
            const float next = cascade + 1u < light.shadowCount ? ShadowViewVisibility(view + ShadowViewFloat4Count, P, light, NoL)
                                                                : 1.0;
            shadow = lerp(shadow, next, blend);
        }
    } else if (light.kind == ForwardLightKindPoint) {
        const float3 direction = P - light.position;
        const float3 magnitude = abs(direction);
        uint face;
        if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) {
            face = direction.x > 0.0 ? 1u : 0u;
        } else if (magnitude.y >= magnitude.z) {
            face = direction.y > 0.0 ? 3u : 2u;
        } else {
            face = direction.z > 0.0 ? 5u : 4u;
        }

        shadow = ShadowViewVisibility(light.shadowFirst + face * ShadowViewFloat4Count, P, light, NoL);
    } else {
        shadow = ShadowViewVisibility(light.shadowFirst, P, light, NoL);
    }

    return shadow;
}

// 광원 하나의 기여다(UE GetDynamicLightingSplit — 색 × mask × 그림자 × (확산·diffuseScale + 반사·
// specularScale)). 그림자 없는 광원의 그림자 항은 ambientOcclusion이다(UE SurfaceShadow 시작값 — Deferred는 화면
// AO, Forward는 1).
float3 ForwardLightContribution(ForwardLight light, ShadingParameters shading, float3 P, float3 N, float3 V,
                                float viewDepth, float ambientOcclusion) {
    if ((light.channels & ForwardPrimitiveLightingChannels) == 0u) {
        return float3(0.0, 0.0, 0.0);
    }

    float3 toLight = light.direction;
    float mask = 1.0;
    bool inverseSquared = false;
    if (light.kind != ForwardLightKindDirectional) {
        // UE GetLocalLightAttenuation·RadialAttenuation·SpotAttenuation.
        toLight = light.position - P;
        const float distSqr = dot(toLight, toLight);
        const float3 L = toLight * rsqrt(distSqr);
        inverseSquared = light.falloffExponent == 0.0;
        if (inverseSquared) {
            mask = Pow2(saturate(1.0 - Pow2(distSqr * Pow2(light.invRadius))));
        } else {
            mask = pow(1.0 - saturate(distSqr * Pow2(light.invRadius)), light.falloffExponent);
        }

        if (light.kind == ForwardLightKindSpot) {
            mask *= Pow2(saturate((dot(L, light.direction) - light.cosOuterCone) * light.invCosConeDifference));
        }
    }

    if (!(mask > 0.0)) {
        return float3(0.0, 0.0, 0.0);
    }

    const ForwardAreaLight area = MakeForwardAreaLight(toLight, light, N, shading.roughness, inverseSquared);
    float3 diffuse;
    float3 specular;
    ForwardDefaultLitBxDF(shading, N, V, area, diffuse, specular);
    const float shadow = light.castsShadows
                             ? ForwardLightShadow(light, P, viewDepth, saturate(dot(N, normalize(toLight))))
                             : ambientOcclusion;
    return light.color * (mask * shadow) * (diffuse * light.diffuseScale + specular * light.specularScale);
}

// 픽셀의 light grid 셀 번호다(UE ComputeLightGridCellIndex — 셀 좌표는 pixel size 나눗셈).
uint ForwardLightGridCell(float4 svPosition, float viewDepth) {
    const uint pixelSize = forwardLightCounts.z;
    const uint2 pixel = uint2(max(svPosition.xy - viewRectMin, float2(0.0, 0.0)));
    const uint x = min(pixel.x / pixelSize, lightGridSize.x - 1u);
    const uint y = min(pixel.y / pixelSize, lightGridSize.y - 1u);
    // near + 9.5 cm보다 가까우면 log2 인자가 0 이하다 — 0단으로 막는다(NaN의 max·uint 변환은 SPIR-V·GLSL에서
    // 정의되지 않는다, CPU LightGridSliceFromDepth와 같다).
    const float argument = viewDepth * lightGridZParams.x + lightGridZParams.y;
    const float sliceValue = argument > 0.0 ? log2(argument) * lightGridZParams.z : 0.0;
    const uint slice = min((uint)max(sliceValue, 0.0), lightGridSize.z - 1u);
    return (slice * lightGridSize.y + y) * lightGridSize.x + x;
}

// 직접광 표면 입력이다(25.3절 — 표면 값만, 머티리얼 문맥 없음).
struct DirectLightingSurface {
    // 셰이딩 위치(카메라 상대 world — PDO를 옮긴 위치)다.
    float3 translatedWorldPosition;
    // 단위 world 법선(양면 부호 적용 — UE GBuffer.WorldNormal)이다.
    float3 normal;
    // 표면에서 카메라 쪽 단위 벡터(UE CameraVector — 직교면 −view 전방)다.
    float3 cameraVector;
    // 픽셀 좌표(xy — light grid 셀)다.
    float4 svPosition;
    ShadingParameters shading;
    // 그림자 없는 광원의 그림자 항(UE ScreenSpaceData.AmbientOcclusion — Deferred는 화면 AO, Forward는 1)이다.
    float ambientOcclusion;
};

// DefaultLit 표면의 직접광 합이다(Unlit 등 다른 모델은 0 — emissive는 호출자가 더한다).
float3 EvaluateDirectLighting(DirectLightingSurface surface) {
    if (surface.shading.shadingModel != ShadingModelDefaultLit) {
        return float3(0.0, 0.0, 0.0);
    }

    const ShadingParameters shading = surface.shading;
    const float3 N = surface.normal;
    const float3 V = surface.cameraVector;
    const float3 P = surface.translatedWorldPosition;
    float3 lighting = float3(0.0, 0.0, 0.0);
    // view 깊이(light grid 셀·CSM 단 선택)다.
    const float viewDepth = mul(float4(P, 1.0), translatedWorldToView).z;
    const uint directionalCount = forwardLightCounts.x;
    for (uint index = 0u; index < directionalCount; ++index) {
        lighting += ForwardLightContribution(LoadForwardLight(index), shading, P, N, V, viewDepth,
                                             surface.ambientOcclusion);
    }

    const uint localCount = forwardLightCounts.y;
    if (localCount > 0u) {
        const uint cell = ForwardLightGridCell(surface.svPosition, viewDepth);
        const uint cellCount = lightGridSize.x * lightGridSize.y * lightGridSize.z;
        const uint start = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints];
        const uint packed = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints + 1u];
        if ((packed & ForwardLightGridOverflowBit) != 0u) {
            // 넘친 셀은 가시 local 전체다(8.1절 보수 대체).
            for (uint local = 0u; local < localCount; ++local) {
                lighting += ForwardLightContribution(LoadForwardLight(directionalCount + local), shading, P, N, V,
                                                     viewDepth, surface.ambientOcclusion);
            }
        } else {
            // 목록은 머리 전체 뒤다(반사 capture가 있으면 머리가 두 벌 — Renderer 30.3절 RS7b3).
            const uint headerCells = cellCount * (reflectionCaptureParameters.y > 0u ? 2u : 1u);
            const uint listBase = headerCells * ForwardLightGridHeaderUints + start;
            for (uint entry = 0u; entry < packed; ++entry) {
                const uint local = DIRECT_LIGHTING_LIGHT_GRID[listBase + entry];
                lighting += ForwardLightContribution(LoadForwardLight(directionalCount + local), shading, P, N, V,
                                                     viewDepth, surface.ambientOcclusion);
            }
        }
    }

    return lighting;
}
