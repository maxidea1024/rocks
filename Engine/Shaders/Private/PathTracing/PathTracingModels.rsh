// 경로 추적의 불투명한 셰이딩 모델이다(Docs/Design/RayScene 12.1·12.3절). BRDF의 값은 Raster의 직접광 식에 크기가 없는 광원
// 하나를 주어 구하고, 다음 방향은 lobe의 분포 가운데 하나에서 고른다. 비쳐 나오는 색은 반대쪽의 Lambert다.
//
// include하기 전에 PathTracingSurfaceTypes.rsh의 조건과 Shading/PreintegratedGf.rsh, Layered/LayeredSlabParameters.rsh가 필요하다.
//
// 사용 예:
//   PathSurface surface = OrientPathSurface(stored, view, roughness);
//   FillPathModel(surface, stored, detail, minimumRoughness);
//   const PathScattering light = EvaluatePathModel(surface, toLight);
//   const PathDirection next = SamplePathModel(surface, random, lobeRandom);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/PathTracing/PathTracingEnergy.rsh"
#include "/Engine/Private/PathTracing/PathTracingSurfaceTypes.rsh"

// GGX lobe 하나의 분포다. 이방성이 없으면 두 α가 같다.
struct PathGgxLobe {
    float3 normal;
    float3 tangent;
    float3 bitangent;
    float2 alpha;
    // lobe의 법선이 등지지 않게 고친 시선과, 두 접선과 법선의 성분이다.
    float3 toViewer;
    float3 view;
    // 분포를 구하는 half 벡터를 Raster의 식과 같은 방법으로 만든다.
    bool isotropic;
    bool halfFromVector;
};

PathGgxLobe MakePathGgxLobe(PathSurface surface, bool second) {
    const bool coated = surface.shading.shadingModel == ShadingModelClearCoat;
    const bool stretched = HasLayeredState(surface.shading.slab.state, LayeredStateAnisotropy);
    const float roughness = second ? surface.secondRoughness : surface.roughness;
    PathGgxLobe lobe;
    lobe.normal = second ? surface.normal : surface.baseNormal;
    lobe.isotropic = !stretched;
    lobe.halfFromVector = coated && !second;
    lobe.alpha = RoughnessToAlpha(roughness).xx;
    BuildOrthonormalBasis(lobe.normal, lobe.tangent, lobe.bitangent);
    if (stretched) {
        lobe.alpha = LayeredAxisAlpha(roughness, surface.shading.slab.anisotropy);
        lobe.tangent = GramSchmidtTangent(surface.shading.tangent, lobe.normal);
        lobe.bitangent = cross(lobe.normal, lobe.tangent);
    }

    const float missing = max(PathMinimumViewCosine - dot(lobe.normal, surface.toViewer), 0.0);
    lobe.toViewer = missing > 0.0 ? normalize(surface.toViewer + lobe.normal * missing) : surface.toViewer;
    lobe.view = float3(dot(lobe.toViewer, lobe.tangent), dot(lobe.toViewer, lobe.bitangent),
                       max(dot(lobe.toViewer, lobe.normal), PathMinimumViewCosine * 0.5));
    return lobe;
}

// 보이는 법선의 분포에서 고른 미세면이 되비춘 방향의 확률이다. 분포는 BRDF와 같은 식이라 매끈한 면의 반올림 오차가 약분된다.
float PathGgxLobePdf(PathGgxLobe lobe, float3 direction) {
    const float3 halfway = normalize(lobe.toViewer + direction);
    float distribution = 0.0;
    if (lobe.isotropic) {
        const float NoH = lobe.halfFromVector
                              ? saturate(dot(lobe.normal, halfway))
                              : InitForwardBxDFContext(lobe.normal, lobe.toViewer, direction).NoH;
        distribution = ForwardDistributionGgx(Pow2(lobe.alpha.x), NoH);
    } else {
        distribution = LayeredAnisotropicDistribution(
            lobe.alpha, float3(dot(lobe.tangent, halfway), dot(lobe.bitangent, halfway), dot(lobe.normal, halfway)));
    }

    // 보이는 법선의 분포 ÷ (4 V·H)에서 V·H가 약분된다.
    return SmithG1GgxAniso(lobe.view, lobe.alpha) * distribution / (4.0 * lobe.view.z);
}

float3 SamplePathGgxLobe(PathGgxLobe lobe, float2 random) {
    const float3 local = SampleGgxVisibleNormal(lobe.view, lobe.alpha, random);
    const float3 halfway = lobe.tangent * local.x + lobe.bitangent * local.y + lobe.normal * local.z;
    return normalize(ReflectDirection(-lobe.toViewer, halfway));
}

// slab이 아닌 모델의 셰이딩 값이다. 세부의 칸은 12.2절의 표다.
ShadingParameters PathClassicShading(RaySurface stored, RaySurfaceDetail detail, float3 normal, float roughness) {
    const LayeredSlab slab = detail.slab;
    SurfaceAttributes attributes = DefaultSurfaceAttributes();
    attributes.shadingModel = stored.shadingModel;
    attributes.baseColor = stored.diffuse;
    attributes.roughness = roughness;
    attributes.subsurfaceColor = slab.fuzzColor;
    attributes.customData0 = slab.hazeWeight;
    if (stored.shadingModel == ShadingModelHair) {
        attributes.baseColor = slab.fuzzColor;
        attributes.metallic = slab.hazeRoughness;
        attributes.specular = slab.fuzzAmount;
    } else if (stored.shadingModel == ShadingModelEye) {
        attributes.specular = stored.f0.y / DielectricSpecularScale;
        attributes.irisPlaneNormalCode = EncodeIrisNormalDelta(detail.tangent, normal);
        attributes.irisCausticCode = EncodeIrisNormalDelta(detail.secondNormal, normal);
    }

    ShadingParameters shading = MakeShadingParameters(attributes);
    shading.diffuseColor = stored.diffuse;
    shading.f0 = stored.f0;
    ApplyViewModeShadingOverride(shading);
    return shading;
}

bool PathModelIsClassic(uint shadingModel) {
    return shadingModel == ShadingModelCloth || shadingModel == ShadingModelEye || shadingModel == ShadingModelHair;
}

float PathSpecularEstimate(PathSurface surface, float3 f0, float roughness) {
    return Luminance(PreintegratedEnvBrdf(f0, roughness, surface.NoV));
}

// Raster의 식이 읽는 값과 lobe의 비율을 채운다. OrientPathSurface를 거친 표면에 부른다. minimumRoughness는 지나온 경로의
// 거칠기이고 모든 lobe의 아래 한계다. conserves는 거친 반사가 잃는 빛을 돌려주는가다(12.6절).
void FillPathModel(inout PathSurface surface, RaySurface stored, RaySurfaceDetail detail, float minimumRoughness,
                   bool conserves) {
    const bool classic = PathModelIsClassic(stored.shadingModel);
    const float side = dot(stored.normal, surface.normal) < 0.0 ? -1.0 : 1.0;
    LayeredSlab slab = detail.slab;
    // 비쳐 나오는 색이다. Subsurface는 앞과 뒤를 나누지 않고 합친 색으로 걷는다.
    float3 behind = float3(0.0, 0.0, 0.0);
    if (stored.shadingModel == ShadingModelSubsurface || stored.shadingModel == ShadingModelTwoSidedFoliage) {
        behind = stored.subsurface;
        BalancePathColors(stored.diffuse, behind);
        if (stored.shadingModel == ShadingModelSubsurface) {
            stored.diffuse += behind;
            behind = float3(0.0, 0.0, 0.0);
        }
    }

    slab.diffuseAlbedo = stored.diffuse;
    slab.f0 = stored.f0;
    slab.roughness = surface.roughness;
    slab.hazeRoughness = max(slab.hazeRoughness, minimumRoughness);
    if (LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume &&
        HasLayeredState(slab.state, LayeredStateMeanFreePath)) {
        // 맨 아래의 부피는 걷는다. 걷지 않는 경로에는 보통 확산이다.
        slab.state = WithLayeredScatterKind(slab.state, LayeredScatterNone);
    }

    if (classic) {
        RaySurfaceDetail facing = detail;
        facing.tangent *= side;
        facing.secondNormal *= side;
        surface.shading = PathClassicShading(stored, facing, surface.normal, surface.roughness);
    } else {
        surface.shading = LayeredSlabShadingParameters(slab, surface.normal, detail.tangent);
    }

    surface.diffuse = surface.shading.diffuseColor;
    surface.f0 = surface.shading.f0;
    surface.weight = slab.weight;
    surface.transmits = stored.shadingModel == ShadingModelTwoSidedFoliage;
    surface.transmission = behind;
    surface.subsurface = PathSubsurfaceOf(stored.shadingModel, slab, surface.diffuse);

    // 반사 lobe 둘의 에너지와 무게다. 무게는 Raster 식이 lobe에 곱하는 것이다.
    const float3 f90 = classic ? saturate(LayeredF90OcclusionScale * surface.f0.g).xxx : LayeredSlabF90(slab);
    float firstRoughness = surface.roughness;
    float firstNoV = surface.NoV;
    float3 secondF0 = surface.f0;
    float3 secondF90 = f90;
    float2 lobeWeights = float2(1.0, 0.0);
    const uint model = surface.shading.shadingModel;
    if (model == ShadingModelClearCoat) {
        surface.baseNormal = detail.secondNormal * side;
        surface.shading.clearCoatBottomNormal = surface.baseNormal;
        surface.secondRoughness = max(slab.hazeRoughness, ClearCoatMinRoughness);
        firstNoV = clamp(dot(surface.baseNormal, surface.toViewer), PathMinimumViewCosine * 0.5, 1.0);
        secondF0 = ClearCoatF0.xxx;
        secondF90 = float3(1.0, 1.0, 1.0);
        lobeWeights.y = slab.hazeWeight;
    } else if (model == ShadingModelSubsurfaceProfile) {
        surface.profileLobes = SubsurfaceProfileDualSpecular(
            SubsurfaceProfileRow(surface.shading.subsurfaceProfile), surface.roughness, surface.shading.opacity);
        const float lowest = max(minimumRoughness, MinimumGgxRoughness);
        surface.profileLobes.roughness0 = max(surface.profileLobes.roughness0, lowest);
        surface.profileLobes.roughness1 = max(surface.profileLobes.roughness1, lowest);
        surface.roughness = surface.profileLobes.roughness0;
        surface.alpha = RoughnessToAlpha(surface.roughness);
        firstRoughness = surface.roughness;
        surface.secondRoughness = surface.profileLobes.roughness1;
        lobeWeights = float2(1.0 - surface.profileLobes.mix, surface.profileLobes.mix);
    } else if (model == ShadingModelCloth) {
        surface.fuzz = slab.fuzzColor * slab.hazeWeight;
        lobeWeights.x = 1.0 - slab.hazeWeight;
    } else if (!classic && HasLayeredState(slab.state, LayeredStateHaze) && slab.hazeWeight > 0.0) {
        surface.secondRoughness = max(slab.hazeRoughness, MinimumGgxRoughness);
        lobeWeights = float2(1.0 - slab.hazeWeight, slab.hazeWeight);
    }

    if (!classic && HasLayeredState(slab.state, LayeredStateFuzz)) {
        surface.fuzz = slab.fuzzColor * slab.fuzzAmount;
    }

    const PathLobeEnergy first = PathLobeEnergyOf(surface.f0, f90, firstRoughness, firstNoV, conserves);
    PathLobeEnergy other = first;
    if (lobeWeights.y > 0.0) {
        other = PathLobeEnergyOf(secondF0, secondF90, surface.secondRoughness, surface.NoV, conserves);
    }

    const bool coated = model == ShadingModelClearCoat;
    if (coated) {
        // 위층이 되비춘 만큼 바닥에 덜 닿는다.
        lobeWeights.x = 1.0 - lobeWeights.y * other.albedo.x;
    }

    const float fuzzRoughness = classic ? LayeredLegacyFuzzRoughness(surface.roughness) : slab.fuzzRoughness;
    const float3 fuzz = surface.fuzz * LayeredFuzzAlbedo(fuzzRoughness, surface.NoV);
    const float3 reflected = first.albedo * lobeWeights.x + other.albedo * lobeWeights.y;
    if (conserves) {
        // Raster 식은 lobe를 더한 값을 준다. Cloth의 잔털도 거기 들어 있다.
        const float3 kept = model == ShadingModelCloth ? fuzz : float3(0.0, 0.0, 0.0);
        const float3 single = first.albedo / first.scale * lobeWeights.x + other.albedo / other.scale * lobeWeights.y;
        surface.specularScale = (reflected + kept) / max(single + kept, 1.0e-6);
        surface.diffuseKept = saturate(1.0 - Luminance(coated ? first.albedo : reflected));
    }

    // lobe마다 되비추는 빛의 어림이다.
    const float glint = LayeredGlintMean(slab);
    const float specular = Luminance(first.albedo) * lobeWeights.x * glint;
    const float second = Luminance(other.albedo) * lobeWeights.y * glint;
    const float diffuse = Luminance(surface.diffuse) * surface.diffuseKept + Luminance(fuzz);
    const float transmission = Luminance(surface.transmission) * surface.diffuseKept;
    const float total = diffuse + specular + second + transmission;
    const float inverse = total > 0.0 ? 1.0 / total : 0.0;
    surface.diffuseShare = diffuse * inverse;
    surface.subsurfaceShare =
        Luminance(surface.diffuse) * surface.diffuseKept * surface.subsurface.weight * inverse;
    surface.specularShare = specular * inverse;
    surface.secondShare = second * inverse;
    surface.transmissionShare = transmission * inverse;
}

// 걷지 않기로 한 경로의 표면이다. 걷는 몫을 빼고 나머지를 그만큼 키운다. subsurfaceShare가 1보다 작아야 한다.
void RemovePathSubsurface(inout PathSurface surface) {
    const float rest = 1.0 - surface.subsurface.weight;
    if (surface.shading.shadingModel == ShadingModelEye) {
        // 흰자의 몫만 줄어든다. 홍채의 몫은 그대로다.
        surface.shading.customData0 = rest > 0.0 ? saturate(surface.shading.customData0 / rest) : 0.0;
    }

    surface.shading.diffuseColor *= rest;
    surface.diffuse *= rest;
    const float scale = 1.0 / (1.0 - surface.subsurfaceShare);
    surface.diffuseShare = max(surface.diffuseShare - surface.subsurfaceShare, 0.0) * scale;
    surface.specularShare *= scale;
    surface.secondShare *= scale;
    surface.transmissionShare *= scale;
    surface.weight *= scale;
    surface.subsurfaceShare = 0.0;
}

// 표면 아래에서 나온 빛이 위의 층들을 지나 눈에 닿는 비율이다. 광원 쪽으로 지나는 몫은 코사인 분포의 방향 하나로 어림한다.
float3 PathSubsurfaceCover(PathSurface surface, float2 random) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(surface.normal, tangent, bitangent);
    const float3 local = CosineHemisphere(random);
    const float3 direction = normalize(tangent * local.x + bitangent * local.y + surface.normal * local.z);
    float3 specular = float3(0.0, 0.0, 0.0);
    float3 transmission = float3(0.0, 0.0, 0.0);
    float3 cover = float3(1.0, 1.0, 1.0);
    ApplyLayeredSlabCover(surface.shading, surface.normal, surface.toViewer, PathUnitLight(surface.normal, direction),
                          cover, specular, transmission);
    return cover;
}

// 되비추는 빛의 어림이다. 그대로 지나갈 확률을 정한다.
float PathModelReflectance(PathSurface surface) {
    return (Luminance(surface.diffuse) + Luminance(surface.fuzz) + Luminance(surface.transmission) +
            PathSpecularEstimate(surface, surface.f0, surface.roughness)) *
           Luminance(surface.weight);
}

// Raster의 직접광 식이다. 비쳐 나오는 몫은 뺀다.
ForwardDirectLightingTerms EvaluatePathModelFront(PathSurface surface, float3 direction) {
    const ShadingParameters shading = surface.shading;
    const float3 N = surface.normal;
    const float3 V = surface.toViewer;
    const ForwardAreaLight area = PathUnitLight(surface.baseNormal, direction);
    ForwardDirectLightingTerms terms;
    if (shading.shadingModel == ShadingModelClearCoat) {
        terms = ForwardClearCoatBxDF(shading, surface.baseNormal, N, V, area);
    } else if (shading.shadingModel == ShadingModelSubsurfaceProfile) {
        terms = ForwardSubsurfaceProfileBxDF(shading, N, V, area, surface.profileLobes, (ForwardProfileTransmission)0,
                                             false, 1.0);
    } else if (shading.shadingModel == ShadingModelCloth) {
        terms = ForwardClothBxDF(shading, N, V, area);
    } else if (shading.shadingModel == ShadingModelEye) {
        // 홍채와 흰자의 확산이 투과의 칸에 온다.
        terms = ForwardEyeBxDF(shading, N, V, area);
        terms.diffuse = terms.transmission;
    } else {
        terms = ForwardDefaultLitTerms(shading, N, V, area);
    }

    // Eye의 확산에는 Raster 식이 이미 1 − Fresnel을 곱했다.
    terms.diffuse *= shading.shadingModel == ShadingModelEye ? 1.0 : surface.diffuseKept;
    terms.specular *= surface.specularScale;
    terms.transmission = float3(0.0, 0.0, 0.0);
    ApplyLayeredSlabCover(shading, N, V, area, terms.diffuse, terms.specular, terms.transmission);
    return terms;
}

float PathModelFrontPdf(PathSurface surface, float3 direction) {
    float pdf = surface.diffuseShare * saturate(dot(surface.baseNormal, direction)) * InversePi;
    if (surface.specularShare > 0.0) {
        pdf += surface.specularShare * PathGgxLobePdf(MakePathGgxLobe(surface, false), direction);
    }

    if (surface.secondShare > 0.0) {
        pdf += surface.secondShare * PathGgxLobePdf(MakePathGgxLobe(surface, true), direction);
    }

    return pdf;
}

PathScattering EvaluatePathModel(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    const float outside = dot(surface.geometryNormal, direction);
    const float NoL = dot(surface.normal, direction);
    if (outside > 0.0 && NoL > 0.0) {
        const ForwardDirectLightingTerms terms = EvaluatePathModelFront(surface, direction);
        result.diffuse = terms.diffuse;
        result.specular = terms.specular;
        result.pdf = PathModelFrontPdf(surface, direction);
    } else if (outside < 0.0 && NoL < 0.0) {
        float3 unused = float3(0.0, 0.0, 0.0);
        result.diffuse = surface.transmission * (-NoL * InversePi * surface.diffuseKept);
        result.pdf = surface.transmissionShare * -NoL * InversePi;
        ApplyLayeredSlabCover(surface.shading, surface.normal, surface.toViewer,
                              PathUnitLight(surface.normal, direction), unused, unused, result.diffuse);
    }

    const float3 weight = surface.weight * surface.coverage;
    result.diffuse *= weight;
    result.specular *= weight;
    return result;
}

// lobe 하나를 비율대로 고르고 그 분포에서 방향을 고른다. 면의 다른 쪽으로 간 방향은 버린다.
PathDirection SamplePathModel(PathSurface surface, float2 random, float lobeRandom) {
    const float diffuseEnd = surface.diffuseShare;
    const float specularEnd = diffuseEnd + surface.specularShare;
    const float secondEnd = specularEnd + surface.secondShare;
    const bool glossy = lobeRandom >= diffuseEnd && lobeRandom < secondEnd;
    float side = 1.0;
    PathDirection result;
    result.refracted = false;
    result.scatter = glossy ? RayPathScatterSpecular : RayPathScatterDiffuse;
    result.roughness = 1.0;
    if (glossy) {
        const bool second = lobeRandom >= specularEnd;
        result.direction = SamplePathGgxLobe(MakePathGgxLobe(surface, second), random);
        result.roughness = second ? surface.secondRoughness : surface.roughness;
    } else {
        side = lobeRandom < diffuseEnd ? 1.0 : -1.0;
        const float3 normal = side > 0.0 ? surface.baseNormal : surface.normal;
        float3 tangent;
        float3 bitangent;
        BuildOrthonormalBasis(normal, tangent, bitangent);
        const float3 local = CosineHemisphere(random);
        result.direction = normalize(tangent * local.x + bitangent * local.y + normal * (local.z * side));
    }

    result.valid = PathSurfaceScatters(surface) && dot(result.direction, surface.geometryNormal) * side > 0.0 &&
                   dot(result.direction, surface.normal) * side > 0.0;
    return result;
}
