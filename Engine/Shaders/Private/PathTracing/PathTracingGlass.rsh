// 거친 유리의 면이 빛을 되비추고 꺾는 식이다(Docs/Design/RayScene 10.14.2절, UE GGXEvalRefraction과 FresnelReflectance, Walter
// 2007). 미세면의 법선은 GGX의 보이는 법선 분포에서 고르고, 그 면의 Fresnel만큼의 확률로 되비춘다. 방향은 모두 표면에서
// 떠나는 단위 벡터이고, 확률은 입체각의 것이다.
//
// 사용 예:
//   const PathGlass glass = MakePathGlass(normal, toViewer, NoV, alpha, f0, frontFace ? ior : 1.0 / ior);
//   const PathGlassDirection next = SamplePathGlass(glass, random, reflectRandom);
//   const PathGlassScattering seen = EvaluatePathGlass(glass, next.direction);     // 무게 = seen.weight
#pragma once

#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"

// 이보다 1에 가까운 굴절률은 여기서 멈춘다. 1이면 꺾인 방향에서 미세면의 법선을 되찾을 수 없다.
static const float PathGlassMinimumIor = 1.001;

struct PathGlass {
    // 빛이 온 쪽을 보는 법선이다.
    float3 normal;
    float3 toViewer;
    float NoV;
    float alpha;
    float f0;
    // 지나간 쪽의 굴절률 ÷ 온 쪽의 굴절률이다.
    float eta;
};

// 이 방향을 고를 확률과, 고른 방향이 나르는 빛의 비율이다. BSDF × cos는 둘의 곱이다.
struct PathGlassScattering {
    float pdf;
    float weight;
};

struct PathGlassDirection {
    float3 direction;
    bool refracted;
};

PathGlass MakePathGlass(float3 normal, float3 toViewer, float NoV, float alpha, float f0, float eta) {
    PathGlass glass;
    glass.normal = normal;
    glass.toViewer = toViewer;
    glass.NoV = NoV;
    glass.alpha = alpha;
    glass.f0 = f0;
    glass.eta = eta < 1.0 ? min(eta, 1.0 / PathGlassMinimumIor) : max(eta, PathGlassMinimumIor);
    return glass;
}

// GGX 분포다. 매끈한 표면에서 1 − cos²의 반올림 오차가 커지지 않게 외적으로 구한다.
float PathGgxDistribution(float alpha, float3 normal, float3 halfway) {
    const float3 across = cross(normal, halfway);
    const float cosine = dot(normal, halfway);
    const float a2 = alpha * alpha;
    const float d = dot(across, across) + cosine * cosine * a2;
    return a2 / (Pi * d * d);
}

// 보이는 법선에서 고른 방향의 무게 G2 ÷ G1이다(높이 상관 Smith).
float PathMaskingRatio(float alpha, float NoV, float NoL) {
    const float a2 = alpha * alpha;
    const float lengthV = sqrt(a2 + (1.0 - a2) * NoV * NoV);
    const float lengthL = sqrt(a2 + (1.0 - a2) * NoL * NoL);
    return NoL * (lengthV + NoV) / (NoV * lengthL + NoL * lengthV);
}

// 유전체의 면이 되비추는 비율이다. 굴절률이 낮은 쪽으로 나갈 때는 꺾인 쪽의 각으로 구하고, 나갈 수 없으면 1이다.
float PathGlassFresnel(float cosIncident, float eta, float f0) {
    float cosine = cosIncident;
    bool leaves = true;
    if (eta < 1.0) {
        const float squared = eta * eta - 1.0 + cosIncident * cosIncident;
        leaves = squared > 0.0;
        cosine = saturate(SafeSqrt(squared) / eta);
    }

    return leaves ? FresnelSchlick(f0, saturate(50.0 * f0), cosine) : 1.0;
}

PathGlassScattering EvaluatePathGlass(PathGlass glass, float3 direction) {
    PathGlassScattering result = (PathGlassScattering)0;
    const float NoL = dot(glass.normal, direction);
    const float masking = SmithG1Ggx(glass.alpha, glass.NoV);
    if (NoL > 0.0) {
        const float3 halfway = normalize(glass.toViewer + direction);
        const float fresnel = PathGlassFresnel(saturate(dot(glass.toViewer, halfway)), glass.eta, glass.f0);
        result.pdf = fresnel * masking * PathGgxDistribution(glass.alpha, glass.normal, halfway) / (4.0 * glass.NoV);
        result.weight = PathMaskingRatio(glass.alpha, glass.NoV, NoL);
    } else if (NoL < 0.0) {
        const float3 across = glass.toViewer + direction * glass.eta;
        const float3 halfway = normalize(glass.eta < 1.0 ? across : -across);
        const float VoH = dot(glass.toViewer, halfway);
        const float LoH = -dot(direction, halfway);
        if (VoH > 0.0 && LoH > 0.0 && dot(glass.normal, halfway) > 0.0) {
            const float fresnel = PathGlassFresnel(saturate(VoH), glass.eta, glass.f0);
            const float visible =
                masking * VoH * PathGgxDistribution(glass.alpha, glass.normal, halfway) / glass.NoV;
            result.pdf = (1.0 - fresnel) * visible * LoH * Square(glass.eta / (VoH - glass.eta * LoH));
            result.weight = PathMaskingRatio(glass.alpha, glass.NoV, -NoL);
        }
    }

    return result;
}

// reflectRandom이 Fresnel보다 작으면 되비춘다.
PathGlassDirection SamplePathGlass(PathGlass glass, float2 random, float reflectRandom) {
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(glass.normal, tangent, bitangent);
    const float3 view = float3(dot(glass.toViewer, tangent), dot(glass.toViewer, bitangent), glass.NoV);
    const float3 local = SampleGgxVisibleNormal(view, glass.alpha.xx, random);
    const float3 halfway = tangent * local.x + bitangent * local.y + glass.normal * local.z;
    const float VoH = saturate(dot(glass.toViewer, halfway));
    PathGlassDirection result;
    result.refracted = reflectRandom >= PathGlassFresnel(VoH, glass.eta, glass.f0);
    if (result.refracted) {
        const float cosine = SafeSqrt(1.0 - (1.0 - VoH * VoH) / (glass.eta * glass.eta));
        result.direction = normalize((halfway * VoH - glass.toViewer) / glass.eta - halfway * cosine);
    } else {
        result.direction = normalize(ReflectDirection(-glass.toViewer, halfway));
    }

    return result;
}
