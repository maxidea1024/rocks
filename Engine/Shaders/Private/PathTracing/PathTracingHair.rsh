// 경로 추적의 머리카락이다(Docs/Design/RayScene 12.3절). 값은 Raster의 HairShading이고 cos를 곱하지 않는다. 셰이딩 법선의 칸은
// 머리카락의 접선이며 빛은 구 전체에서 들어온다.
//
// 방향은 (접선과 이루는 각의 사인, 접선 둘레의 각)으로 고른다. dω는 둘의 미분의 곱이다. 되비춤(R), 뚫고 지나감(TT), 안에서 한 번
// 튕김(TRT)은 사인이 lobe의 치우침과 폭을 갖는 자른 logistic 분포이고, 여러 번 산란한 몫은 구 전체에서 고르다.
//
// include하기 전에 PathTracingSurfaceTypes.rsh의 조건이 필요하다.
#pragma once

#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/PathTracing/PathTracingSurfaceTypes.rsh"

static const uint PathHairLobes = 3u;
// lobe마다 고를 비율이다. 나머지는 구 전체에서 고르게 고른다.
static const float PathHairShares[PathHairLobes] = {0.25, 0.25, 0.15};
static const float PathHairUniformShare = 0.35;
// lobe의 치우침과, 거칠기의 제곱에 곱해 폭이 되는 값이다(HairShading의 alpha와 width). R의 폭은 √2를 곱한 것이다.
static const float PathHairShifts[PathHairLobes] = {-0.07, 0.035, 0.14};
static const float PathHairWidths[PathHairLobes] = {1.41421356, 0.5, 2.0};
// 둘레의 각의 logistic 분포의 폭이다. 0이면 고르다. HairShading의 exp(k cosφ)에 맞는 표준편차 1 ÷ √k에서 정했다.
static const float PathHairAzimuthScales[PathHairLobes] = {0.0, 0.29, 0.134};
// logistic 분포의 폭 ÷ 표준편차이고, 너무 좁지 않게 막는 값이다.
static const float PathHairLogisticRatio = 0.6;
static const float PathHairMinimumScale = 0.002;

// [low, high]에서 자른 logistic 분포다.
struct PathLogistic {
    float center;
    float scale;
    float low;
    float high;
};

float PathLogisticCumulative(PathLogistic distribution, float value) {
    return 1.0 / (1.0 + exp(-(value - distribution.center) / distribution.scale));
}

float PathLogisticPdf(PathLogistic distribution, float value) {
    const float edge = exp(-abs(value - distribution.center) / distribution.scale);
    const float inside = PathLogisticCumulative(distribution, distribution.high) -
                         PathLogisticCumulative(distribution, distribution.low);
    return edge / (distribution.scale * Pow2(1.0 + edge) * inside);
}

float SamplePathLogistic(PathLogistic distribution, float random) {
    const float cumulative = lerp(PathLogisticCumulative(distribution, distribution.low),
                                  PathLogisticCumulative(distribution, distribution.high), random);
    const float bounded = clamp(cumulative, 1.0e-7, 1.0 - 1.0e-7);
    const float value = distribution.center - distribution.scale * log(1.0 / bounded - 1.0);
    return clamp(value, distribution.low, distribution.high);
}

// 접선 방향의 사인의 분포다. 중심은 되비춘 원뿔에서 치우친 만큼이다.
PathLogistic PathHairLongitude(PathSurface surface, uint lobe, float sinViewer) {
    PathLogistic distribution;
    distribution.center = clamp(PathHairShifts[lobe] - sinViewer, -1.0, 1.0);
    distribution.scale =
        max(PathHairLogisticRatio * PathHairWidths[lobe] * Pow2(surface.roughness), PathHairMinimumScale);
    distribution.low = -1.0;
    distribution.high = 1.0;
    return distribution;
}

PathLogistic PathHairAzimuth(uint lobe) {
    PathLogistic distribution;
    distribution.center = 0.0;
    distribution.scale = max(PathHairAzimuthScales[lobe], 1.0e-3);
    distribution.low = -Pi;
    distribution.high = Pi;
    return distribution;
}

// TT만 눈의 반대쪽에 모인다.
float PathHairAzimuthCenter(uint lobe) {
    return lobe == 1u ? Pi : 0.0;
}

// 접선에 수직이고 눈 쪽을 보는 축과, 그 둘에 수직인 축이다.
void PathHairAxes(PathSurface surface, out float3 toward, out float3 across) {
    BuildOrthonormalBasis(surface.normal, toward, across);
    const float3 level = surface.toViewer - surface.normal * dot(surface.normal, surface.toViewer);
    if (dot(level, level) > 1.0e-8) {
        toward = normalize(level);
        across = cross(surface.normal, toward);
    }
}

PathSurface MakePathHairSurface(RaySurface stored, RaySurfaceDetail detail, PathView view, float roughness) {
    PathSurface surface = (PathSurface)0;
    surface.model = PathModelHair;
    surface.geometryNormal = view.geometryNormal;
    surface.normal = stored.normal;
    surface.baseNormal = stored.normal;
    surface.toViewer = view.toViewer;
    surface.roughness = max(roughness, HairMinRoughness);
    surface.transmits = true;
    surface.weight = detail.slab.weight;
    surface.coverage = 1.0;
    // 고르는 비율은 PathHairShares다. 이 칸은 빛을 내보낸다는 표시다.
    surface.diffuseShare = 1.0;
    // 안내 그림의 색이다.
    surface.diffuse = detail.slab.fuzzColor;
    SurfaceAttributes attributes = DefaultSurfaceAttributes();
    attributes.shadingModel = ShadingModelHair;
    attributes.baseColor = detail.slab.fuzzColor;
    attributes.metallic = detail.slab.hazeRoughness;
    attributes.specular = detail.slab.fuzzAmount;
    attributes.roughness = surface.roughness;
    surface.shading = MakeShadingParameters(attributes);
    return surface;
}

float PathHairPdf(PathSurface surface, float3 direction) {
    float3 toward;
    float3 across;
    PathHairAxes(surface, toward, across);
    const float sinViewer = dot(surface.normal, surface.toViewer);
    const float sinLight = clamp(dot(surface.normal, direction), -1.0, 1.0);
    const float azimuth = atan2(dot(direction, across), dot(direction, toward));
    float pdf = PathHairUniformShare * InversePi * 0.25;
    [unroll]
    for (uint lobe = 0u; lobe < PathHairLobes; ++lobe) {
        float around = InversePi * 0.5;
        if (PathHairAzimuthScales[lobe] > 0.0) {
            float turned = azimuth - PathHairAzimuthCenter(lobe);
            turned += turned < -Pi ? TwoPi : 0.0;
            around = PathLogisticPdf(PathHairAzimuth(lobe), turned);
        }

        pdf += PathHairShares[lobe] * around *
               PathLogisticPdf(PathHairLongitude(surface, lobe, sinViewer), sinLight);
    }

    return pdf;
}

PathScattering EvaluatePathHair(PathSurface surface, float3 direction) {
    PathScattering result = (PathScattering)0;
    // 광원의 자리에서 온 빛이 모두 닿는다. backlit은 직접광의 값 1이다.
    result.diffuse = HairShading(surface.shading, direction, surface.toViewer, surface.normal, 1.0, 1.0, 0.0) *
                     (surface.weight * surface.coverage);
    result.pdf = PathHairPdf(surface, direction);
    return result;
}

PathDirection SamplePathHair(PathSurface surface, float2 random, float lobeRandom) {
    float3 toward;
    float3 across;
    PathHairAxes(surface, toward, across);
    const float sinViewer = dot(surface.normal, surface.toViewer);
    float sinLight = random.x * 2.0 - 1.0;
    float azimuth = (random.y * 2.0 - 1.0) * Pi;
    float roughness = 1.0;
    float first = 0.0;
    [unroll]
    for (uint lobe = 0u; lobe < PathHairLobes; ++lobe) {
        const float last = first + PathHairShares[lobe];
        if (lobeRandom >= first && lobeRandom < last) {
            roughness = surface.roughness;
            sinLight = SamplePathLogistic(PathHairLongitude(surface, lobe, sinViewer), random.x);
            if (PathHairAzimuthScales[lobe] > 0.0) {
                azimuth =
                    SamplePathLogistic(PathHairAzimuth(lobe), random.y) + PathHairAzimuthCenter(lobe);
            }
        }

        first = last;
    }

    const float cosLight = SafeSqrt(1.0 - sinLight * sinLight);
    PathDirection result;
    result.valid = PathSurfaceScatters(surface);
    result.refracted = false;
    result.scatter = RayPathScatterDiffuse;
    result.roughness = roughness;
    result.direction = normalize(surface.normal * sinLight +
                                 (toward * cos(azimuth) + across * sin(azimuth)) * cosLight);
    return result;
}
