// 경로가 맞은 표면의 BSDF를 구하고 다음 방향을 고른다(Docs/Design/RayScene 10.5·10.14·12장). 불투명한 셰이딩 모델은
// PathTracingModels.rsh, 머리카락은 PathTracingHair.rsh에 있다. 유리는 되비추고 꺾고, 매질의 자리는 위상 함수로 흩뿌린다. 볼륨 조명을
// 받는 반투명은 두 쪽의 빛을 lobe 하나로 받는다.
//
// include하기 전에 LAYERED_SLAB_SHADING, CLEAR_COAT_BOTTOM_NORMAL, IRIS_NORMAL을 1로 정의하고 Lighting/DirectLighting.rsh,
// Shading/PreintegratedGf.rsh, Layered/LayeredSlabParameters.rsh를 include해야 한다.
//
// 사용 예:
//   const PathSurface surface = MakePathSurface(raySurface, detail, behind, view, minimumRoughness, glass, conserves);
//   const PathScattering light = EvaluatePathSurface(surface, toLight);        // BRDF × cos와 이 방향을 고를 확률
//   const PathDirection next = SamplePathSurface(surface, random, lobeRandom);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/PathTracing/PathTracingEnergy.rsh"
#include "/Engine/Private/PathTracing/PathTracingGlass.rsh"
#include "/Engine/Private/PathTracing/PathTracingHair.rsh"
#include "/Engine/Private/PathTracing/PathTracingModels.rsh"
#include "/Engine/Private/PathTracing/PathTracingSurfaceTypes.rsh"
#include "/Engine/Private/PathTracing/PathTracingVolumetricLobe.rsh"
#include "/Engine/Private/Shading/ThinSlab.rsh"

// 유리의 표면이다. 얇은 유리는 꺾이지 않으면 뒤의 빛이 그대로 지나가고(transparency), 꺾이면 지나는 lobe가 된다.
PathSurface MakePathGlassSurface(RaySurface stored, RaySurfaceTransparency behind, PathView view, float roughness,
                                 float3 weight) {
    PathSurface surface = OrientPathSurface(stored, view, roughness);
    surface.transmits = true;
    surface.coverage = 1.0;
    surface.weight = weight;
    surface.f0 = LargestPathComponent(stored.f0).xxx;
    if (behind.kind == RaySurfaceKindThin) {
        const ThinSlabWeights slab = ComputeThinSlab(behind.color, surface.f0, surface.NoV, behind.ior);
        const bool bends = behind.ior > 0.0;
        surface.model = PathModelThinGlass;
        surface.f0 = slab.reflected;
        surface.transmission = bends ? slab.transmitted : float3(0.0, 0.0, 0.0);
        surface.transmittedRoughness =
            max(ThinSlabTransmittedRoughness(surface.roughness, behind.ior), MinimumGgxRoughness);
        surface.transmits = bends;
        surface.coverage = behind.detail;
        surface.transparency =
            (1.0 - behind.detail).xxx + (bends ? float3(0.0, 0.0, 0.0) : slab.transmitted * behind.detail);
        const float reflected = Luminance(surface.f0);
        const float bent = Luminance(surface.transmission);
        const float passed = Luminance(surface.transparency);
        const float total = reflected + bent;
        const float either = passed + total * surface.coverage;
        surface.specularShare = total > 0.0 ? reflected / total : 0.0;
        surface.transmissionShare = total > 0.0 ? bent / total : 0.0;
        surface.passing = either > 0.0 ? passed / either : 0.0;
    } else {
        surface.model = PathModelSolidGlass;
        surface.eta = view.frontFace ? behind.ior : 1.0 / max(behind.ior, 1.0e-3);
        surface.specularShare = 1.0;
        // 여러 겹 표면이 덮지 않은 만큼은 곧게 지나간다.
        const float uncovered = RaySurfaceUncovered(behind);
        const float either = uncovered + Luminance(weight);
        surface.transparency = uncovered.xxx;
        surface.passing = either > 0.0 ? uncovered / either : 0.0;
    }

    return surface;
}

// 거친 유리가 잃는 빛을 돌려준다(12.6절). MakePathSurface가 준 표면에 한 번 부른다. 유리가 아니면 그대로다.
void ConservePathGlass(inout PathSurface surface, ByteAddressBuffer table) {
    if (surface.model == PathModelSolidGlass) {
        surface.specularScale = (1.0 / PathGlassAlbedo(table, surface.NoV, surface.roughness, surface.eta)).xxx;
    } else if (surface.model == PathModelThinGlass) {
        surface.specularScale = (1.0 / PathMirrorAlbedo(table, surface.NoV, surface.roughness)).xxx;
        surface.transmittedScale = 1.0 / PathMirrorAlbedo(table, surface.NoV, surface.transmittedRoughness);
    }
}

// 매질이나 볼륨 안에서 흩어진 자리다. 법선이 없다.
PathSurface MakePathMediumSurface(float3 toViewer, PathPhase phase) {
    PathSurface surface = (PathSurface)0;
    surface.model = PathModelMedium;
    surface.toViewer = toViewer;
    surface.roughness = 1.0;
    surface.phase = phase;
    surface.transmits = true;
    surface.diffuseShare = 1.0;
    surface.coverage = 1.0;
    surface.weight = float3(1.0, 1.0, 1.0);
    return surface;
}

// 표면 아래를 걸은 빛이 나가는 자리다. 색은 걸음의 무게에 이미 들어 있으므로 흰 확산 표면이다.
PathSurface MakePathExitSurface(float3 geometryNormal, float3 normal) {
    PathSurface surface = (PathSurface)0;
    surface.model = PathModelExit;
    surface.geometryNormal = geometryNormal;
    surface.normal = dot(normal, geometryNormal) < 0.0 ? -normal : normal;
    surface.baseNormal = surface.normal;
    surface.toViewer = geometryNormal;
    surface.NoV = 1.0;
    surface.roughness = 1.0;
    surface.diffuse = float3(1.0, 1.0, 1.0);
    surface.diffuseShare = 1.0;
    surface.coverage = 1.0;
    surface.weight = float3(1.0, 1.0, 1.0);
    return surface;
}

// 행성의 땅이다. 확산만 한다(13.4절).
PathSurface MakePathGroundSurface(float3 normal, float3 albedo) {
    PathSurface surface = MakePathExitSurface(normal, normal);
    surface.diffuse = albedo;
    return surface;
}

// 볼륨 조명을 받는 반투명이다(13.11절). 두 쪽의 빛을 모두 받고, 되비추는 lobe는 하나다.
PathSurface MakePathVolumetricSurface(RaySurface stored, RaySurfaceTransparency behind, PathView view) {
    PathSurface surface = OrientPathSurface(stored, view, 1.0);
    surface.model = PathModelVolumetric;
    surface.diffuse = stored.diffuse;
    surface.directionality = 2.0 * behind.detail;
    surface.transmits = true;
    surface.diffuseShare = 1.0;
    surface.coverage = behind.coverage;
    surface.transparency = behind.color;
    const float passed = Luminance(surface.transparency);
    const float either = passed + Luminance(surface.diffuse) * surface.coverage;
    surface.passing = either > 0.0 ? passed / either : 0.0;
    return surface;
}

// 유리면서 glass가 참이면 유리의 표면이고, 아니면 보통 표면이다. 부르는 쪽이 behind.coverage(opacity)의 확률로 고른다.
// minimumRoughness는 지나온 경로의 거칠기다. conserves는 보통 표면에만 걸린다. 유리는 ConservePathGlass를 따로 부른다.
PathSurface MakePathSurface(RaySurface stored, RaySurfaceDetail detail, RaySurfaceTransparency behind, PathView view,
                            float minimumRoughness, bool glass, bool conserves) {
    const float roughness = max(stored.roughness, minimumRoughness);
    if (stored.shadingModel == RaySurfaceModelVolumetric) {
        return MakePathVolumetricSurface(stored, behind, view);
    }

    if (glass) {
        return MakePathGlassSurface(stored, behind, view, roughness, detail.slab.weight);
    }

    if (stored.shadingModel == ShadingModelHair) {
        return MakePathHairSurface(stored, detail, view, roughness);
    }

    PathSurface surface = OrientPathSurface(stored, view, roughness);
    FillPathModel(surface, stored, detail, minimumRoughness, conserves);
    // 유리의 opacity는 이미 고르는 확률이 되었으므로, 표면이 덮지 않은 만큼만 지나간다.
    if (behind.kind == RaySurfaceKindStraight) {
        surface.coverage = behind.coverage;
        surface.transparency = behind.color;
    } else {
        surface.coverage = behind.kind == RaySurfaceKindThin ? behind.detail : 1.0;
        surface.transparency = RaySurfaceUncovered(behind).xxx;
    }

    const float passed = Luminance(surface.transparency);
    const float either = passed + PathModelReflectance(surface) * surface.coverage;
    surface.passing = either > 0.0 ? passed / either : 0.0;
    return surface;
}

// 유리판이다. 지나간 빛은 되비춘 방향을 면의 반대쪽으로 뒤집은 것과 같다.
PathScattering EvaluatePathThinGlass(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    const float NoL = dot(surface.normal, direction);
    const bool through = NoL < 0.0;
    const float roughness = through ? surface.transmittedRoughness : surface.roughness;
    const float alpha = RoughnessToAlpha(roughness);
    const float3 mirrored = through ? direction - surface.normal * (2.0 * NoL) : direction;
    const float3 halfway = normalize(surface.toViewer + mirrored);
    const float pdf = SmithG1Ggx(alpha, surface.NoV) * PathGgxDistribution(alpha, surface.normal, halfway) /
                      (4.0 * surface.NoV);
    result.pdf = pdf * (through ? surface.transmissionShare : surface.specularShare);
    result.specular = (through ? surface.transmission * surface.transmittedScale : surface.f0 * surface.specularScale) *
                      (pdf * PathMaskingRatio(alpha, surface.NoV, max(abs(NoL), 1.0e-6)) * surface.coverage);
    return result;
}

PathGlass PathGlassOf(PathSurface surface) {
    return MakePathGlass(surface.normal, surface.toViewer, surface.NoV, surface.alpha, surface.f0.x, surface.eta);
}

// 유리는 셰이딩 법선과 면 법선이 다른 쪽을 가리키는 방향을 버린다.
PathScattering EvaluatePathGlassSurface(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    if (dot(surface.normal, direction) * dot(surface.geometryNormal, direction) > 0.0) {
        if (surface.model == PathModelThinGlass) {
            result = EvaluatePathThinGlass(surface, direction);
        } else {
            const PathGlassScattering seen = EvaluatePathGlass(PathGlassOf(surface), direction);
            result.specular = surface.specularScale * (seen.pdf * seen.weight);
            result.pdf = seen.pdf;
        }

        result.specular *= surface.weight;
    }

    return result;
}

PathScattering EvaluatePathExit(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    if (dot(surface.geometryNormal, direction) > 0.0) {
        result.pdf = saturate(dot(surface.normal, direction)) * InversePi;
        result.diffuse = surface.diffuse * result.pdf;
    }

    return result;
}

PathScattering EvaluatePathVolumetric(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    result.pdf = PathVolumetricLobe(surface.directionality, dot(surface.normal, direction));
    result.diffuse = surface.diffuse * (surface.coverage * result.pdf);
    return result;
}

PathScattering EvaluatePathSurface(PathSurface surface, float3 direction) {
    // 모든 갈래가 같은 변수를 채운다.
    PathScattering result = (PathScattering)0;
    if (surface.model == PathModelMedium) {
        const float cosine = dot(surface.toViewer, direction);
        result.pdf = PathPhasePdf(surface.phase, cosine);
        result.diffuse = EvaluatePathPhase(surface.phase, cosine);
    } else if (surface.model == PathModelHair) {
        result = EvaluatePathHair(surface, direction);
    } else if (surface.model == PathModelExit) {
        result = EvaluatePathExit(surface, direction);
    } else if (surface.model == PathModelVolumetric) {
        result = EvaluatePathVolumetric(surface, direction);
    } else if (surface.model == PathModelSurface) {
        result = EvaluatePathModel(surface, direction);
    } else {
        result = EvaluatePathGlassSurface(surface, direction);
    }

    return result;
}

// 보이는 법선에서 고른 미세면이 되비춘 방향이다.
float3 SamplePathReflection(PathSurface surface, float alpha, float2 random) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(surface.normal, tangent, bitangent);
    const float3 view = float3(dot(surface.toViewer, tangent), dot(surface.toViewer, bitangent), surface.NoV);
    const float3 local = SampleGgxVisibleNormal(view, alpha.xx, random);
    const float3 halfway = tangent * local.x + bitangent * local.y + surface.normal * local.z;
    return normalize(ReflectDirection(-surface.toViewer, halfway));
}

PathDirection SamplePathGlassSurface(PathSurface surface, float2 random, float lobeRandom) {
    PathDirection result;
    result.scatter = RayPathScatterSpecular;
    result.roughness = surface.roughness;
    if (surface.model == PathModelThinGlass) {
        result.refracted = lobeRandom >= surface.specularShare;
        result.roughness = result.refracted ? surface.transmittedRoughness : surface.roughness;
        const float3 reflected = SamplePathReflection(surface, RoughnessToAlpha(result.roughness), random);
        const float NoL = dot(surface.normal, reflected);
        result.direction = result.refracted ? reflected - surface.normal * (2.0 * NoL) : reflected;
        result.valid = NoL > 0.0 && PathSurfaceScatters(surface);
    } else {
        const PathGlassDirection next = SamplePathGlass(PathGlassOf(surface), random, lobeRandom);
        result.refracted = next.refracted;
        result.direction = next.direction;
        result.valid = dot(surface.normal, next.direction) * (next.refracted ? -1.0 : 1.0) > 0.0;
    }

    const float side = result.refracted ? -1.0 : 1.0;
    result.valid = result.valid && dot(surface.geometryNormal, result.direction) * side > 0.0;
    return result;
}

PathDirection SamplePathMedium(PathSurface surface, float2 random, float lobeRandom) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(-surface.toViewer, tangent, bitangent);
    const float3 local = SamplePathPhase(surface.phase, random, lobeRandom);
    PathDirection result;
    result.valid = true;
    result.refracted = false;
    result.scatter = RayPathScatterVolume;
    result.roughness = 1.0;
    result.direction = normalize(tangent * local.x + bitangent * local.y - surface.toViewer * local.z);
    return result;
}

PathDirection SamplePathVolumetric(PathSurface surface, float2 random) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(surface.normal, tangent, bitangent);
    const float cosine = SamplePathVolumetricLobe(surface.directionality, random.x);
    const float sine = sqrt(saturate(1.0 - cosine * cosine));
    const float angle = TwoPi * random.y;
    PathDirection result;
    result.valid = PathSurfaceScatters(surface);
    result.refracted = false;
    result.scatter = RayPathScatterDiffuse;
    result.roughness = 1.0;
    result.direction =
        normalize(tangent * (cos(angle) * sine) + bitangent * (sin(angle) * sine) + surface.normal * cosine);
    return result;
}

PathDirection SamplePathSurface(PathSurface surface, float2 random, float lobeRandom) {
    PathDirection result;
    if (surface.model == PathModelMedium) {
        result = SamplePathMedium(surface, random, lobeRandom);
    } else if (surface.model == PathModelHair) {
        result = SamplePathHair(surface, random, lobeRandom);
    } else if (surface.model == PathModelVolumetric) {
        result = SamplePathVolumetric(surface, random);
    } else if (surface.model == PathModelSurface || surface.model == PathModelExit) {
        // 나가는 자리에는 확산의 분포만 있다.
        result = SamplePathModel(surface, random, lobeRandom);
    } else {
        result = SamplePathGlassSurface(surface, random, lobeRandom);
    }

    return result;
}

// 이 표면을 떠난 그림자 광선이 거친 유리를 지날 수 있는 만큼이다(10.14.5절, UE GetAverageRoughness). 확산하는 표면은 1이고,
// 금속과 유리는 자기 거칠기다.
float PathShadowRoughness(PathSurface surface) {
    float roughness = surface.model == PathModelHair ? 1.0 : surface.roughness;
    if (surface.model == PathModelSurface) {
        // 이 F0부터 금속으로 보고, 끝에서는 모두 금속이다(UE F0ToMetallic).
        const float strongest = LargestPathComponent(surface.f0);
        roughness = lerp(1.0, roughness, saturate((strongest - 0.08) / (0.4 - 0.08)));
    }

    return roughness;
}
