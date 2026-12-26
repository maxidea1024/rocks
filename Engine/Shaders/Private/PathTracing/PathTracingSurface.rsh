// 경로가 맞은 표면의 BSDF를 구하고 다음 방향을 고른다(Docs/Design/RayScene 10.5·10.14절). 불투명한 표면의 식은 Raster의
// 직접광과 같다: 확산(ForwardDiffuse), GGX와 Smith joint 근사와 Schlick의 반사, 비쳐 나오는 색은 반대쪽의 Lambert다. 유리는
// 되비추고 꺾고, 매질의 자리는 위상 함수로 흩뿌린다.
//
// include하기 전에 Lighting/DirectLighting.rsh와 Shading/PreintegratedGf.rsh를 include해야 한다. 방향은 모두 표면에서
// 떠나는 world 단위 벡터이고, 확률은 입체각의 것이다.
//
// 사용 예:
//   const PathSurface surface = MakePathSurface(raySurface, behind, view, roughness, glass);
//   const PathScattering light = EvaluatePathSurface(surface, toLight);        // BRDF × cos와 이 방향을 고를 확률
//   const PathDirection next = SamplePathSurface(surface, random, lobeRandom);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Common/HenyeyGreenstein.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/PathTracing/PathTracingGlass.rsh"
#include "/Engine/Private/RayTracing/RaySurface.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"
#include "/Engine/Private/Shading/ThinSlab.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 셰이딩 법선이 눈을 등지면 눈 쪽으로 이만큼 돌아온 것으로 본다.
static const float PathMinimumViewCosine = 1.0e-3;

// 표면의 식이다: 보통 표면, 속이 찬 유리와 물, 두께가 없는 유리판, 매질 안의 한 자리.
static const uint PathModelSurface = 0u;
static const uint PathModelSolidGlass = 1u;
static const uint PathModelThinGlass = 2u;
static const uint PathModelMedium = 3u;

// 광선이 표면에 닿은 모습이다.
struct PathView {
    // 광선이 온 쪽을 보는 면 법선과, 그쪽을 보는 방향이다.
    float3 geometryNormal;
    float3 toViewer;
    bool frontFace;
};

struct PathSurface {
    // PathModel* 가운데 하나다.
    uint model;
    // 광선이 온 쪽을 보는 면 법선과 셰이딩 법선이다.
    float3 geometryNormal;
    float3 normal;
    float3 toViewer;
    float NoV;
    float roughness;
    float alpha;
    float3 diffuse;
    // 반사의 F0이다. 유리판은 판이 되비추는 비율이다.
    float3 f0;
    // 반대쪽으로 비쳐 나오는 색이다. 굴절하는 유리판은 판을 지나는 비율이다.
    float3 transmission;
    // 유리판을 지난 빛의 거칠기다.
    float transmittedRoughness;
    // 지나간 쪽 ÷ 온 쪽의 굴절률이다. 속이 찬 유리만 쓴다.
    float eta;
    // 매질의 위상 g다.
    float phaseG;
    // 뒤에 있는 광원의 빛도 받는다.
    bool transmits;
    // lobe마다 고를 비율이다. 합은 1이고, 빛을 내보내지 않는 표면은 모두 0이다.
    float diffuseShare;
    float specularShare;
    float transmissionShare;
    // BRDF에 곱하는 비율과, 뒤의 빛에 곱하는 색이다(10.13.2절). 불투명한 표면은 1과 0이다.
    float coverage;
    float3 transparency;
    // 튕기지 않고 그대로 지나갈 확률이다.
    float passing;
};

// BRDF × cos와, 이 방향을 고를 확률이다.
struct PathScattering {
    float3 diffuse;
    float3 specular;
    float pdf;
};

struct PathDirection {
    bool valid;
    // 유리를 지나갔다. 튕김이지만 카메라 광선의 성질을 지킨다.
    bool refracted;
    // 고른 lobe의 종류다(RayPathScatter*). refracted면 뜻이 없다.
    uint scatter;
    float3 direction;
    // 고른 lobe의 거칠기다.
    float roughness;
};

bool PathSurfaceScatters(PathSurface surface) {
    return surface.coverage * (surface.diffuseShare + surface.specularShare + surface.transmissionShare) > 0.0;
}

// 눈을 보는 법선과 방향을 채운다. 나머지는 0이다.
PathSurface OrientPathSurface(RaySurface stored, PathView view, float roughness) {
    PathSurface surface = (PathSurface)0;
    surface.geometryNormal = view.geometryNormal;
    surface.normal = dot(stored.normal, view.geometryNormal) < 0.0 ? -stored.normal : stored.normal;
    // 고르기와 확률이 같은 방향을 봐야 하므로 여기서 한 번만 고친다.
    const float missing = max(PathMinimumViewCosine - dot(surface.normal, view.toViewer), 0.0);
    surface.toViewer = normalize(view.toViewer + surface.normal * missing);
    surface.NoV = clamp(dot(surface.normal, surface.toViewer), PathMinimumViewCosine * 0.5, 1.0);
    surface.roughness = max(roughness, MinimumGgxRoughness);
    surface.alpha = RoughnessToAlpha(surface.roughness);
    return surface;
}

// 유리의 표면이다. 얇은 유리는 꺾이지 않으면 뒤의 빛이 그대로 지나가고(transparency), 꺾이면 지나는 lobe가 된다.
PathSurface MakePathGlassSurface(RaySurface stored, RaySurfaceTransparency behind, PathView view, float roughness) {
    PathSurface surface = OrientPathSurface(stored, view, roughness);
    surface.transmits = true;
    surface.coverage = 1.0;
    surface.f0 = max(stored.f0.x, max(stored.f0.y, stored.f0.z)).xxx;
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
    }

    return surface;
}

// 매질 안에서 흩어진 자리다. 법선이 없다.
PathSurface MakePathMediumSurface(float3 toViewer, float phaseG) {
    PathSurface surface = (PathSurface)0;
    surface.model = PathModelMedium;
    surface.toViewer = toViewer;
    surface.roughness = 1.0;
    surface.phaseG = phaseG;
    surface.transmits = true;
    surface.diffuseShare = 1.0;
    surface.coverage = 1.0;
    return surface;
}

// 유리면서 glass가 참이면 유리의 표면이고, 아니면 보통 표면이다. 부르는 쪽이 behind.coverage(opacity)의 확률로 고른다.
PathSurface MakePathSurface(RaySurface stored, RaySurfaceTransparency behind, PathView view, float roughness,
                            bool glass) {
    if (glass) {
        return MakePathGlassSurface(stored, behind, view, roughness);
    }

    const bool transmits =
        stored.shadingModel == ShadingModelSubsurface || stored.shadingModel == ShadingModelTwoSidedFoliage;
    PathSurface surface = OrientPathSurface(stored, view, roughness);
    surface.transmits = transmits;
    surface.diffuse = stored.diffuse;
    surface.f0 = stored.f0;
    surface.transmission = transmits ? stored.subsurface : float3(0.0, 0.0, 0.0);
    const float diffuse = Luminance(surface.diffuse);
    const float specular = Luminance(PreintegratedEnvBrdf(surface.f0, surface.roughness, surface.NoV));
    const float transmission = Luminance(surface.transmission);
    const float total = diffuse + specular + transmission;
    const float inverse = total > 0.0 ? 1.0 / total : 0.0;
    surface.diffuseShare = diffuse * inverse;
    surface.specularShare = specular * inverse;
    surface.transmissionShare = transmission * inverse;
    // 유리의 opacity는 이미 고르는 확률이 되었으므로, 유리판이 덮지 않은 만큼만 지나간다.
    const bool straight = behind.kind == RaySurfaceKindStraight;
    const float covered = behind.kind == RaySurfaceKindThin ? behind.detail : 1.0;
    surface.coverage = straight ? behind.coverage : covered;
    surface.transparency = straight ? behind.color : (1.0 - covered).xxx;
    const float passed = Luminance(surface.transparency);
    const float either = passed + total * surface.coverage;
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
    result.specular = (through ? surface.transmission : surface.f0) *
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
            result.specular = (seen.pdf * seen.weight).xxx;
            result.pdf = seen.pdf;
        }
    }

    return result;
}

PathScattering EvaluatePathSurface(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    if (surface.model == PathModelMedium) {
        result.pdf = HenyeyGreensteinPhase(surface.phaseG, dot(surface.toViewer, direction));
        result.diffuse = result.pdf.xxx;
        return result;
    }

    if (surface.model != PathModelSurface) {
        return EvaluatePathGlassSurface(surface, direction);
    }

    const float NoL = dot(surface.normal, direction);
    const float outside = dot(surface.geometryNormal, direction);
    if (outside > 0.0 && NoL > 0.0) {
        const ForwardBxDFContext context = InitForwardBxDFContext(surface.normal, surface.toViewer, direction);
        ForwardAreaLight area = (ForwardAreaLight)0;
        area.NoL = NoL;
        area.roughDiffuseWeight = 1.0;
        const float distribution =
            PathGgxDistribution(surface.alpha, surface.normal, normalize(surface.toViewer + direction));
        const float a2 = surface.alpha * surface.alpha;
        result.diffuse = ForwardDiffuse(surface.diffuse, surface.roughness, context, area) * NoL;
        result.specular = ForwardFresnelSchlick(surface.f0, context.VoH) *
                          (distribution * ForwardVisibilitySmithJointApprox(a2, surface.NoV, NoL) * NoL);
        // 보이는 법선의 분포 ÷ (4 V·H)에서 V·H가 약분된다.
        result.pdf = surface.diffuseShare * NoL * InversePi +
                     surface.specularShare * SmithG1Ggx(surface.alpha, surface.NoV) * distribution /
                         (4.0 * surface.NoV);
    } else if (outside < 0.0 && NoL < 0.0) {
        result.diffuse = surface.transmission * (-NoL * InversePi);
        result.pdf = surface.transmissionShare * -NoL * InversePi;
    }

    result.diffuse *= surface.coverage;
    result.specular *= surface.coverage;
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

PathDirection SamplePathMedium(PathSurface surface, float2 random) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(-surface.toViewer, tangent, bitangent);
    const float3 local = HenyeyGreensteinDirection(random, surface.phaseG);
    PathDirection result;
    result.valid = true;
    result.refracted = false;
    result.scatter = RayPathScatterVolume;
    result.roughness = 1.0;
    result.direction = normalize(tangent * local.x + bitangent * local.y - surface.toViewer * local.z);
    return result;
}

// lobe 하나를 비율대로 고르고 그 분포에서 방향을 고른다. 면 법선의 뒤로 간 방향은 버린다.
PathDirection SamplePathSurface(PathSurface surface, float2 random, float lobeRandom) {
    if (surface.model == PathModelMedium) {
        return SamplePathMedium(surface, random);
    }

    if (surface.model != PathModelSurface) {
        return SamplePathGlassSurface(surface, random, lobeRandom);
    }

    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(surface.normal, tangent, bitangent);
    const bool diffuse = lobeRandom < surface.diffuseShare;
    const bool specular = !diffuse && lobeRandom < surface.diffuseShare + surface.specularShare;
    float side = 1.0;
    PathDirection result;
    result.refracted = false;
    result.scatter = specular ? RayPathScatterSpecular : RayPathScatterDiffuse;
    result.roughness = 1.0;
    if (specular) {
        result.direction = SamplePathReflection(surface, surface.alpha, random);
        result.roughness = surface.roughness;
    } else {
        side = diffuse ? 1.0 : -1.0;
        const float3 local = CosineHemisphere(random);
        result.direction =
            normalize(tangent * local.x + bitangent * local.y + surface.normal * (local.z * side));
    }

    result.valid = PathSurfaceScatters(surface) && dot(result.direction, surface.geometryNormal) * side > 0.0 &&
                   dot(result.direction, surface.normal) * side > 0.0;
    return result;
}

// 이 표면을 떠난 그림자 광선이 거친 유리를 지날 수 있는 만큼이다(10.14.5절, UE GetAverageRoughness). 확산하는 표면은 1이고,
// 금속과 유리는 자기 거칠기다.
float PathShadowRoughness(PathSurface surface) {
    float roughness = surface.roughness;
    if (surface.model == PathModelSurface) {
        const float strongest = max(surface.f0.x, max(surface.f0.y, surface.f0.z));
        // 이 F0부터 금속으로 보고, 끝에서는 모두 금속이다(UE F0ToMetallic).
        roughness = lerp(1.0, roughness, saturate((strongest - 0.08) / (0.4 - 0.08)));
    }

    return roughness;
}
