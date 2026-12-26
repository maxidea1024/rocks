// 경로가 맞은 표면의 BRDF를 구하고 다음 방향을 고른다(Docs/Design/RayScene 10.5절). 식은 Raster의 직접광과 같다: 확산
// (ForwardDiffuse), GGX와 Smith joint 근사와 Schlick의 반사, 비쳐 나오는 색은 반대쪽의 Lambert다.
//
// include하기 전에 Lighting/DirectLighting.rsh와 Shading/PreintegratedGf.rsh를 include해야 한다. 방향은 모두 표면에서
// 떠나는 world 단위 벡터이고, 확률은 입체각의 것이다.
//
// 사용 예:
//   const PathSurface surface = MakePathSurface(raySurface, behind, place.normal, -direction, roughness);
//   const PathScattering light = EvaluatePathSurface(surface, toLight);        // BRDF × cos와 이 방향을 고를 확률
//   const PathDirection next = SamplePathSurface(surface, random, lobeRandom);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/RayTracing/RaySurface.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"

// 셰이딩 법선이 눈을 등지면 눈 쪽으로 이만큼 돌아온 것으로 본다.
static const float PathMinimumViewCosine = 1.0e-3;

struct PathSurface {
    // 광선이 온 쪽을 보는 면 법선과 셰이딩 법선이다.
    float3 geometryNormal;
    float3 normal;
    float3 toViewer;
    float NoV;
    float roughness;
    float alpha;
    float3 diffuse;
    float3 f0;
    float3 transmission;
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
    float3 direction;
    // 고른 lobe의 거칠기다.
    float roughness;
};

bool PathSurfaceScatters(PathSurface surface) {
    return surface.coverage * (surface.diffuseShare + surface.specularShare + surface.transmissionShare) > 0.0;
}

PathSurface MakePathSurface(RaySurface stored, RaySurfaceTransparency behind, float3 geometryNormal, float3 toViewer,
                            float roughness) {
    const bool transmits =
        stored.shadingModel == ShadingModelSubsurface || stored.shadingModel == ShadingModelTwoSidedFoliage;
    PathSurface surface;
    surface.geometryNormal = geometryNormal;
    surface.normal = dot(stored.normal, geometryNormal) < 0.0 ? -stored.normal : stored.normal;
    // 고르기와 확률이 같은 방향을 봐야 하므로 여기서 한 번만 고친다.
    const float missing = max(PathMinimumViewCosine - dot(surface.normal, toViewer), 0.0);
    surface.toViewer = normalize(toViewer + surface.normal * missing);
    surface.NoV = saturate(dot(surface.normal, surface.toViewer));
    surface.roughness = max(roughness, MinimumGgxRoughness);
    surface.alpha = RoughnessToAlpha(surface.roughness);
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
    surface.coverage = behind.coverage;
    surface.transparency = behind.transparency;
    const float passed = Luminance(behind.transparency);
    const float either = passed + total * behind.coverage;
    surface.passing = either > 0.0 ? passed / either : 0.0;
    return surface;
}

// GGX 분포다. 매끈한 표면에서 1 − cos²의 반올림 오차가 커지지 않게 외적으로 구한다.
float PathGgxDistribution(float alpha, float3 normal, float3 halfway) {
    const float3 across = cross(normal, halfway);
    const float cosine = dot(normal, halfway);
    const float a2 = alpha * alpha;
    const float d = dot(across, across) + cosine * cosine * a2;
    return a2 / (Pi * d * d);
}

PathScattering EvaluatePathSurface(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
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

// lobe 하나를 비율대로 고르고 그 분포에서 방향을 고른다. 면 법선의 뒤로 간 방향은 버린다.
PathDirection SamplePathSurface(PathSurface surface, float2 random, float lobeRandom) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(surface.normal, tangent, bitangent);
    const bool diffuse = lobeRandom < surface.diffuseShare;
    const bool specular = !diffuse && lobeRandom < surface.diffuseShare + surface.specularShare;
    float side = 1.0;
    PathDirection result;
    result.roughness = 1.0;
    if (specular) {
        const float3 view = float3(dot(surface.toViewer, tangent), dot(surface.toViewer, bitangent), surface.NoV);
        const float3 local = SampleGgxVisibleNormal(view, surface.alpha.xx, random);
        const float3 halfway = tangent * local.x + bitangent * local.y + surface.normal * local.z;
        result.direction = normalize(ReflectDirection(-surface.toViewer, halfway));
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
