// 직접광 공용 함수다(Docs/Design/Renderer 24.5절 RS1d·25.3절 RS2a — Forward+ base pass와 Deferred 조명
// pass가 같은 함수를 부른다). UE ForwardLightingCommon.ush·DeferredLightingCommon.ush
// GetDynamicLightingSplit·GetLocalLightAttenuation, CapsuleLightIntegrate.ush CreateCapsuleIntegrateLight,
// ShadingModels.ush DefaultLitBxDF·SpecularGGX·EnergyNormalization·New_a2, BRDF.ush SphereMaxNoH·D_GGX·
// Vis_SmithJointApprox·F_Schlick, CapsuleLight.ush SphereHorizonCosWrap를 그대로 옮겼다. 그림자 항은 1(RS3),
// 에너지 보존 항은 UE 기본처럼 끈다. 광원 데이터 배치는 Renderer/LightGrid.h PackForwardLightData와 같다
// (UE도 clustered deferred가 같은 ForwardLightData를 읽는다 — 이름은 그대로 둔다).
//
// include하기 전에 광원 데이터(float4 Buffer)와 grid(uint Buffer) 이름을 정의한다:
//   #define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
//   #define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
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

#if !defined(DIRECT_LIGHTING_LIGHT_DATA) || !defined(DIRECT_LIGHTING_LIGHT_GRID)
#error "DIRECT_LIGHTING_LIGHT_DATA and DIRECT_LIGHTING_LIGHT_GRID must name the light data and grid buffers"
#endif

// 광원 데이터의 광원당 float4 수, 종류, 칸 2 w의 channel 배수다(LightGrid.h와 같다).
static const uint ForwardLightFloat4Count = 6u;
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

// 광원 하나의 기여다(UE GetDynamicLightingSplit — 색 × mask × (확산·diffuseScale + 반사·specularScale)).
float3 ForwardLightContribution(ForwardLight light, ShadingParameters shading, float3 P, float3 N, float3 V) {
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
    return light.color * mask * (diffuse * light.diffuseScale + specular * light.specularScale);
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
    const uint directionalCount = forwardLightCounts.x;
    for (uint index = 0u; index < directionalCount; ++index) {
        lighting += ForwardLightContribution(LoadForwardLight(index), shading, P, N, V);
    }

    const uint localCount = forwardLightCounts.y;
    if (localCount > 0u) {
        const float viewDepth = mul(float4(P, 1.0), translatedWorldToView).z;
        const uint cell = ForwardLightGridCell(surface.svPosition, viewDepth);
        const uint cellCount = lightGridSize.x * lightGridSize.y * lightGridSize.z;
        const uint start = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints];
        const uint packed = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints + 1u];
        if ((packed & ForwardLightGridOverflowBit) != 0u) {
            // 넘친 셀은 가시 local 전체다(8.1절 보수 대체).
            for (uint local = 0u; local < localCount; ++local) {
                lighting += ForwardLightContribution(LoadForwardLight(directionalCount + local), shading, P, N, V);
            }
        } else {
            const uint listBase = cellCount * ForwardLightGridHeaderUints + start;
            for (uint entry = 0u; entry < packed; ++entry) {
                const uint local = DIRECT_LIGHTING_LIGHT_GRID[listBase + entry];
                lighting += ForwardLightContribution(LoadForwardLight(directionalCount + local), shading, P, N, V);
            }
        }
    }

    return lighting;
}
