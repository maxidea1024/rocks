#include <Renderer/VolumetricCloudShadow.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>

// 볼륨 구름 그림자 맵의 CPU 몫이다(Docs/Design/Renderer 44.5d절 VC4).
namespace rocks::render {

namespace {

constexpr double ShadowKilometersToCentimeters = 1.0e5;
constexpr double ShadowCentimetersToKilometers = 1.0e-5;
constexpr double ShadowCentimetersToMeters = 0.01;
constexpr double ShadowKilometersToMeters = 1000.0;
// 셰이더 소멸 자르기(UE SampleExtinctionCoefficients — 44.5b절 [0, 65000])다.
constexpr double ShadowMaxExtinction = 65000.0;
// 첫 표본의 자리(UE ShadowT = 0.5)다.
constexpr double ShadowFirstSample = 0.5;
// 표면 구름 그림자를 받는 광원이 없음을 뜻하는 광원 데이터 번호다(44.5d절 VC4b3 — 셰이더는 음수를
// 없음으로 읽는다).
constexpr double CloudShadowNoSurfaceLight = -1.0;

// 구 교차 해 둘(가까운 것 먼저 — UE RayIntersectSphereSolution)이다. 판별식이 음이면 거짓이다.
bool ShadowSphereRoots(const Vec3d& origin, const Vec3d& direction, const Vec3d& center,
                       double radius, double& nearT, double& farT) noexcept {
    const Vec3d local = origin - center;
    const double a = Dot(direction, direction);
    const double b = 2.0 * Dot(direction, local);
    const double c = Dot(local, local) - radius * radius;
    const double discriminant = b * b - 4.0 * a * c;
    if (!(discriminant >= 0.0)) {
        return false;
    }

    const double root = platform::PlatformMath::Sqrt(discriminant);
    nearT = (-b - root) / (2.0 * a);
    farT = (-b + root) / (2.0 * a);
    return true;
}

double ShadowSnapComponent(double value, double snap) noexcept {
    return platform::PlatformMath::Floor((value + 0.5 * snap) / snap) * snap;
}

// UE FMath::RoundToFloat(c × h) ÷ h(:1862–1867)다.
double ShadowSnapToGrid(double component, double halfResolution) noexcept {
    return platform::PlatformMath::Floor(component * halfResolution + 0.5) / halfResolution;
}

Vec3d ShadowProject(const Mat4d& matrix, const Vec3d& position, double& z) noexcept {
    const Vec4d clip = Vec4d::Point(position) * matrix;
    z = clip.z / clip.w;
    return Vec3d(clip.x / clip.w, clip.y / clip.w, z);
}

shader::ShaderFloat4 ShadowFloat4(double x, double y, double z, double w) noexcept {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
            static_cast<float>(w)};
}

VolumetricCloudShadowTexel ShadowLerpTexel(const VolumetricCloudShadowTexel& a,
                                           const VolumetricCloudShadowTexel& b, double t) noexcept {
    VolumetricCloudShadowTexel result;
    result.frontDepthKm = a.frontDepthKm + (b.frontDepthKm - a.frontDepthKm) * t;
    result.meanExtinction = a.meanExtinction + (b.meanExtinction - a.meanExtinction) * t;
    result.maxOpticalDepth = a.maxOpticalDepth + (b.maxOpticalDepth - a.maxOpticalDepth) * t;
    return result;
}

} // namespace

bool VolumetricCloudShadowMapWanted(const RenderLightDesc* light,
                                    const VolumetricCloudSettings& settings) noexcept {
    return settings.shadowMap && light != nullptr && light->kind == RenderLightKind::Directional &&
           light->atmosphereSunLightIndex >= 0 &&
           static_cast<uint32>(light->atmosphereSunLightIndex) < VolumetricCloudShadowMaxLights &&
           light->castCloudShadows && light->cloudShadowStrength > 0.0f;
}

uint32 VolumetricCloudShadowMapResolution(const RenderLightDesc& light,
                                          const VolumetricCloudSettings& settings) noexcept {
    // UE는 float 곱을 int32로 버린다(:429).
    const float scaled = static_cast<float>(VolumetricCloudShadowBaseResolution) *
                         light.cloudShadowMapResolutionScale;
    const uint32 resolution = static_cast<uint32>(scaled);
    return math::Min(resolution, settings.shadowMapMaxResolution);
}

VolumetricCloudShadowMap VolumetricCloudShadowMapOf(const VolumetricCloudLayer& layer,
                                                    const RenderLightDesc& light,
                                                    const VolumetricCloudSettings& settings,
                                                    const Vec3d& cameraCm,
                                                    uint64 frameIndex) noexcept {
    VolumetricCloudShadowMap map;
    map.resolution = VolumetricCloudShadowMapResolution(light, settings);
    map.strength = light.cloudShadowStrength;
    map.depthBias = light.cloudShadowDepthBias;
    // 광원이 나아가는 방향이다(RenderLightDesc::direction은 광원 쪽).
    map.traceDirection = -light.direction.NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const Vec3d& d = map.traceDirection;

    const double radius =
        static_cast<double>(light.cloudShadowExtent) * ShadowKilometersToCentimeters;
    const double lightDistance =
        settings.shadowMapLightDistanceOverride > 0.0f
            ? static_cast<double>(settings.shadowMapLightDistanceOverride) *
                  ShadowKilometersToCentimeters
            : 2.0 * radius;
    const double farPlane = 2.0 * lightDistance;
    map.farDepthKm = farPlane * ShadowCentimetersToKilometers;

    // 기준점은 카메라 아래 행성 표면 점을 snap한 것이다(UE :1835–1845).
    const Vec3d centerCm = layer.centerKm * ShadowKilometersToCentimeters;
    const Vec3d planetUp = (cameraCm - centerCm).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    Vec3d anchor = centerCm + planetUp * (layer.planetRadiusKm * ShadowKilometersToCentimeters);
    const double snap =
        static_cast<double>(settings.shadowMapSnapLength) * ShadowKilometersToCentimeters;
    anchor = Vec3d(ShadowSnapComponent(anchor.x, snap), ShadowSnapComponent(anchor.y, snap),
                   ShadowSnapComponent(anchor.z, snap));
    map.anchorCm = anchor;
    map.lightPositionCm = anchor - d * lightDistance;

    // UE TLookAtMatrix(광원 위치, 기준점, up)·TReversedZOrthoMatrix(2R, 2R, 1/far, 0)다.
    const Vec3d up = math::Abs(d.z) > VolumetricCloudShadowUpThreshold ? Vec3d(1.0, 0.0, 0.0)
                                                                       : Vec3d(0.0, 0.0, 1.0);
    const Vec3d zAxis = (anchor - map.lightPositionCm).NormalizedOr(d);
    const Vec3d xAxis = Cross(up, zAxis).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    const Vec3d yAxis = Cross(zAxis, xAxis);
    const Vec3d& eye = map.lightPositionCm;
    const Mat4d view = Mat4d::FromRows(
        Vec4d(xAxis.x, yAxis.x, zAxis.x, 0.0), Vec4d(xAxis.y, yAxis.y, zAxis.y, 0.0),
        Vec4d(xAxis.z, yAxis.z, zAxis.z, 0.0),
        Vec4d(-Dot(eye, xAxis), -Dot(eye, yAxis), -Dot(eye, zAxis), 1.0));
    const double width = 2.0 * radius;
    const Mat4d projection =
        Mat4d::FromRows(Vec4d(1.0 / width, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0 / width, 0.0, 0.0),
                        Vec4d(0.0, 0.0, -1.0 / farPlane, 0.0), Vec4d(0.0, 0.0, 1.0, 1.0));
    Mat4d viewProjection = view * projection;
    if (settings.shadowMapSnapToPixelGrid && map.resolution > 0) {
        // world 원점이 pixel 격자에 놓이게 clip을 옮긴다(UE :1854–1880).
        const double halfResolution =
            static_cast<double>(map.resolution) * VolumetricCloudShadowPixelGridFactor;
        double originZ = 0.0;
        const Vec3d origin = ShadowProject(viewProjection, Vec3d(), originZ);
        const Vec3d offset(ShadowSnapToGrid(origin.x, halfResolution) - origin.x,
                           ShadowSnapToGrid(origin.y, halfResolution) - origin.y, 0.0);
        viewProjection = viewProjection * Mat4d::Translation(offset);
    }

    map.worldToLightClip = viewProjection;
    auto inverse = viewProjection.TryInverse();
    map.lightClipToWorld = inverse ? inverse.Value() : Mat4d::Identity();

    // 지평선의 해는 표본을 늘린다(UE :1890–1895).
    const double base =
        math::Max(VolumetricCloudShadowMinSampleCount,
                  math::Min(VolumetricCloudShadowBaseSampleCount *
                                static_cast<double>(light.cloudShadowRaySampleCountScale),
                            static_cast<double>(settings.shadowMapRaySampleMaxCount)));
    const double horizonScale =
        math::Max(0.0, static_cast<double>(settings.shadowMapRaySampleHorizonMultiplier) - 1.0);
    const double cosine = math::Abs(Dot(planetUp, -d));
    const double horizon =
        cosine > 0.0 ? math::Clamp(VolumetricCloudShadowHorizonNumerator / cosine, 0.0, 1.0) : 1.0;
    map.sampleCount = base + horizonScale * base * horizon;

    // 시간 필터가 켜지면 1/2 해상도로 추적하고 오프셋을 돌린다(UE :1788–1809).
    if (settings.shadowMapTemporalNewFrameWeight < 1.0f) {
        map.tracingResolution = map.resolution >> 1;
        map.tracingScale = VolumetricCloudShadowHalfTracingScale;
        const uint64 status = frameIndex % VolumetricCloudShadowFrameCycle;
        map.tracingOffset =
            IntVec2(status == 1 || status == 2 ? 1 : 0, status == 1 || status == 3 ? 1 : 0);
    } else {
        map.tracingResolution = map.resolution;
    }

    return map;
}

Mat4d VolumetricCloudShadowTranslatedToClip(const VolumetricCloudShadowMap& map,
                                            const Vec3d& viewCameraCm) noexcept {
    return Mat4d::Translation(viewCameraCm) * map.worldToLightClip;
}

Mat4d VolumetricCloudShadowClipToTranslated(const VolumetricCloudShadowMap& map,
                                            const Vec3d& viewCameraCm) noexcept {
    return map.lightClipToWorld * Mat4d::Translation(-viewCameraCm);
}

VolumetricCloudShadowConstants
ComputeVolumetricCloudShadowConstants(const VolumetricCloudLayer& layer,
                                      const VolumetricCloudShadowMap& map,
                                      const Vec3d& viewCameraCm) noexcept {
    VolumetricCloudShadowConstants constants;
    constants.cloudShadowClipToTranslated =
        ToShaderMatrix(VolumetricCloudShadowClipToTranslated(map, viewCameraCm));
    constants.cloudShadowTrace =
        ShadowFloat4(map.farDepthKm, map.strength, map.depthBias, map.sampleCount);
    const double resolution = static_cast<double>(math::Max(map.resolution, 1u));
    constants.cloudShadowTracing =
        ShadowFloat4(static_cast<double>(map.tracingScale), map.tracingOffset.x,
                     map.tracingOffset.y, 1.0 / resolution);
    constants.cloudShadowDirection =
        ShadowFloat4(map.traceDirection.x, map.traceDirection.y, map.traceDirection.z, resolution);
    const Vec3d center = layer.centerKm - viewCameraCm * ShadowCentimetersToKilometers;
    constants.cloudShadowLayerCenterKm =
        ShadowFloat4(center.x, center.y, center.z, layer.planetRadiusKm);
    constants.cloudShadowLayerRadiiKm =
        ShadowFloat4(layer.bottomRadiusKm, layer.topRadiusKm, 0.0, 0.0);
    return constants;
}

CloudShadowSamplingConstants ComputeCloudShadowSamplingConstants(
    const VolumetricCloudShadowMap* const (&maps)[VolumetricCloudShadowMaxLights],
    const RenderLightDesc (&lights)[VolumetricCloudShadowMaxLights],
    const int32 (&directional)[VolumetricCloudShadowMaxLights], uint32 vertexPasses,
    const Vec3d& viewCameraCm) noexcept {
    shader::ShaderFloat4x4 matrices[VolumetricCloudShadowMaxLights];
    shader::ShaderFloat4 sampling[VolumetricCloudShadowMaxLights];
    double surfaceLight[VolumetricCloudShadowMaxLights] = {CloudShadowNoSurfaceLight,
                                                           CloudShadowNoSurfaceLight};
    for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
        if (maps[light] == nullptr) {
            matrices[light] = ToShaderMatrix(Mat4d::Identity());
            sampling[light] = ShadowFloat4(1.0, 0.0, 0.0, 0.0);
            continue;
        }

        matrices[light] =
            ToShaderMatrix(VolumetricCloudShadowTranslatedToClip(*maps[light], viewCameraCm));
        sampling[light] =
            ShadowFloat4(maps[light]->farDepthKm, lights[light].cloudShadowOnSurfaceStrength,
                         lights[light].cloudShadowOnAtmosphereStrength, 1.0);
        if (lights[light].cloudShadowOnSurfaceStrength > 0.0f && directional[light] >= 0) {
            surfaceLight[light] = static_cast<double>(directional[light]);
        }
    }

    CloudShadowSamplingConstants constants;
    constants.cloudShadowTranslatedToClip0 = matrices[0];
    constants.cloudShadowTranslatedToClip1 = matrices[1];
    constants.cloudShadowSampling0 = sampling[0];
    constants.cloudShadowSampling1 = sampling[1];
    // 정점 경로 대표 맵은 view directional 번호 0 광원의 맵이다(UE GetCloudShadowmapLightIndex —
    // 대기 광원 0을 먼저 본다).
    double vertexMap = CloudShadowNoSurfaceLight;
    if (surfaceLight[0] == 0.0) {
        vertexMap = 0.0;
    } else if (surfaceLight[1] == 0.0) {
        vertexMap = 1.0;
    }

    constants.cloudShadowLights = ShadowFloat4(surfaceLight[0], surfaceLight[1], vertexMap,
                                               static_cast<double>(vertexPasses));
    constants.skyOpaqueShadow0 = ShadowFloat4(0.0, 0.0, 0.0, 0.0);
    constants.skyOpaqueShadow1 = ShadowFloat4(0.0, 0.0, 0.0, 0.0);
    constants.skyOpaqueShadowMapOffset = ShadowFloat4(0.0, 0.0, 0.0, 0.0);
    return constants;
}

uint32 CloudShadowVertexPasses(const VolumetricCloudSettings& settings) noexcept {
    return (settings.cloudShadowOnForwardLitTranslucent ? CloudShadowVertexTranslucent : 0u) |
           (settings.cloudShadowOnSingleLayerWater ? CloudShadowVertexWater : 0u);
}

CloudSkyAoSamplingConstants ComputeCloudSkyAoSamplingConstants(const VolumetricCloudShadowMap* map,
                                                               const Vec3d& viewCameraCm) noexcept {
    CloudSkyAoSamplingConstants constants;
    if (map == nullptr) {
        constants.cloudSkyAoTranslatedToClip = ToShaderMatrix(Mat4d::Identity());
        constants.cloudSkyAoSampling = ShadowFloat4(1.0, 0.0, 0.0, 0.0);
        return constants;
    }

    constants.cloudSkyAoTranslatedToClip =
        ToShaderMatrix(VolumetricCloudShadowTranslatedToClip(*map, viewCameraCm));
    constants.cloudSkyAoSampling = ShadowFloat4(map->farDepthKm, 1.0, 0.0, 0.0);
    return constants;
}

void PackCloudShadowSamplingBuffer(
    const CloudShadowSamplingConstants& constants, const CloudSkyAoSamplingConstants& skyAo,
    shader::ShaderFloat4 (&out)[CloudShadowSamplingBufferFloat4Count]) noexcept {
    static_assert(CloudShadowSamplingBufferSampling ==
                      VolumetricCloudShadowMaxLights * CloudShadowSamplingBufferMatrixRows,
                  "the sampling rows follow the matrix rows of every light");
    static_assert(CloudShadowSamplingBufferLights ==
                      CloudShadowSamplingBufferSampling + VolumetricCloudShadowMaxLights,
                  "the lights row follows the sampling rows");
    static_assert(CloudShadowSamplingBufferSkyAoMatrix == CloudShadowSamplingBufferLights + 1,
                  "the sky AO matrix rows follow the lights row");
    static_assert(CloudShadowSamplingBufferSkyAoSampling ==
                      CloudShadowSamplingBufferSkyAoMatrix + CloudShadowSamplingBufferMatrixRows,
                  "the sky AO sampling row follows its matrix rows");
    static_assert(CloudShadowSamplingBufferSkyOpaque == CloudShadowSamplingBufferSkyAoSampling + 1,
                  "the sky opaque shadow rows follow the sky AO sampling row");
    static_assert(CloudShadowSamplingBufferSkyOpaqueMapOffset ==
                      CloudShadowSamplingBufferSkyOpaque + VolumetricCloudShadowMaxLights,
                  "the map offset row follows the sky opaque shadow rows");
    static_assert(sizeof(CloudShadowSamplingConstants) + sizeof(CloudSkyAoSamplingConstants) ==
                      CloudShadowSamplingBufferFloat4Count * sizeof(shader::ShaderFloat4),
                  "the buffer holds every constant");
    const shader::ShaderFloat4x4* matrices[VolumetricCloudShadowMaxLights] = {
        &constants.cloudShadowTranslatedToClip0, &constants.cloudShadowTranslatedToClip1};
    for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
        for (uint32 row = 0; row < CloudShadowSamplingBufferMatrixRows; ++row) {
            const float (&values)[4] = matrices[light]->m[row];
            shader::ShaderFloat4& target = out[light * CloudShadowSamplingBufferMatrixRows + row];
            target.x = values[0];
            target.y = values[1];
            target.z = values[2];
            target.w = values[3];
        }
    }

    out[CloudShadowSamplingBufferSampling] = constants.cloudShadowSampling0;
    out[CloudShadowSamplingBufferSampling + 1] = constants.cloudShadowSampling1;
    out[CloudShadowSamplingBufferLights] = constants.cloudShadowLights;
    for (uint32 row = 0; row < CloudShadowSamplingBufferMatrixRows; ++row) {
        const float (&values)[4] = skyAo.cloudSkyAoTranslatedToClip.m[row];
        shader::ShaderFloat4& target = out[CloudShadowSamplingBufferSkyAoMatrix + row];
        target.x = values[0];
        target.y = values[1];
        target.z = values[2];
        target.w = values[3];
    }

    out[CloudShadowSamplingBufferSkyAoSampling] = skyAo.cloudSkyAoSampling;
    out[CloudShadowSamplingBufferSkyOpaque] = constants.skyOpaqueShadow0;
    out[CloudShadowSamplingBufferSkyOpaque + 1] = constants.skyOpaqueShadow1;
    out[CloudShadowSamplingBufferSkyOpaqueMapOffset] = constants.skyOpaqueShadowMapOffset;
}

namespace {

// 맵 texel 하나의 광선이다(UE MainPS :2108–2162).
struct ShadowRay {
    // 층에 들어가는 점(world cm), 원점부터 층 구간(cm), 표본 간격(m)이다.
    Vec3d onLayerCm;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
    double stepMeters = 0.0;
};

// 표본을 쌓는 합이다.
struct ShadowSums {
    double nearDepthCm = 0.0;
    double extinction = 0.0;
    double mediumCount = 0.0;
    double opticalDepth = 0.0;
};

double ShadowDefaultFarCm(const VolumetricCloudShadowMap& map) noexcept {
    return map.farDepthKm * ShadowKilometersToCentimeters;
}

// texel의 광선을 정한다. 추적할 구간이 없으면 texel에 그 값을 쓰고 거짓이다.
bool BeginShadowRay(const VolumetricCloudLayer& layer, const VolumetricCloudShadowMap& map,
                    const IntVec2& tracingTexel, ShadowRay& ray,
                    VolumetricCloudShadowTexel& texel) noexcept {
    texel = VolumetricCloudShadowTexel();
    if (map.resolution == 0) {
        return false;
    }

    // SV 위치(픽셀 + 0.5) × 배율 + 오프셋 → uv → near 평면(clip z 1) world 점이다(UE :2108–2111).
    const double resolution = static_cast<double>(map.resolution);
    const double scale = static_cast<double>(map.tracingScale);
    const double u =
        ((static_cast<double>(tracingTexel.x) + 0.5) * scale + map.tracingOffset.x) / resolution;
    const double v =
        ((static_cast<double>(tracingTexel.y) + 0.5) * scale + map.tracingOffset.y) / resolution;
    const Vec4d clip(u * 2.0 - 1.0, v * -2.0 + 1.0, 1.0, 1.0);
    const Vec4d homogeneous = clip * map.lightClipToWorld;
    const Vec3d nearCm = Vec3d(homogeneous.x, homogeneous.y, homogeneous.z) / homogeneous.w;
    const Vec3d& d = map.traceDirection;

    const Vec3d originKm = nearCm * ShadowCentimetersToKilometers;
    double topNear = 0.0;
    double topFar = 0.0;
    if (!ShadowSphereRoots(originKm, d, layer.centerKm, layer.topRadiusKm, topNear, topFar)) {
        texel.frontDepthKm = map.farDepthKm;
        return false;
    }

    double tMin = topNear;
    double tMax = topFar;
    double bottomNear = 0.0;
    double bottomFar = 0.0;
    if (ShadowSphereRoots(originKm, d, layer.centerKm, layer.bottomRadiusKm, bottomNear,
                          bottomFar)) {
        // 바닥이 앞에 있어야 층 위에서 내려오는 광선이고, 아니면 층 아래 안쪽에서 시작이라
        // (0, 0, 0)이다(UE :2128–2145).
        if (!(bottomNear > 0.0 && bottomFar > 0.0)) {
            return false;
        }

        const double top = math::Max(0.0, math::Min(topNear, topFar));
        const double bottom = math::Min(bottomNear, bottomFar);
        tMin = math::Min(bottom, top);
        tMax = math::Max(bottom, top);
    }

    ray.tMinCm = math::Max(0.0, tMin) * ShadowKilometersToCentimeters;
    ray.tMaxCm = math::Max(0.0, tMax) * ShadowKilometersToCentimeters;
    ray.onLayerCm = nearCm + d * ray.tMinCm;
    ray.stepMeters = map.sampleCount > 0.0
                         ? (ray.tMaxCm - ray.tMinCm) * ShadowCentimetersToMeters / map.sampleCount
                         : 0.0;
    return true;
}

// 회색 소멸 sigma(1/m)인 표본을 쌓는다. sampleCm는 층에 들어간 점부터의 거리다.
void AccumulateShadow(ShadowSums& sums, double sigma, double sampleCm, double stepMeters) noexcept {
    if (sigma > 0.0) {
        sums.nearDepthCm = math::Min(sums.nearDepthCm, sampleCm);
        sums.mediumCount += 1.0;
    }

    sums.extinction += sigma;
    sums.opticalDepth += sigma * stepMeters;
}

// 회색 소멸·광학 깊이에 세기를 곱한다(UE :2211–2215).
VolumetricCloudShadowTexel FinishShadow(const VolumetricCloudShadowMap& map, const ShadowRay& ray,
                                        const ShadowSums& sums) noexcept {
    VolumetricCloudShadowTexel texel;
    texel.meanExtinction = map.strength * sums.extinction / math::Max(1.0, sums.mediumCount);
    texel.maxOpticalDepth = map.strength * sums.opticalDepth;
    const double front = sums.nearDepthCm == ShadowDefaultFarCm(map)
                             ? ray.tMaxCm * ShadowCentimetersToKilometers
                             : (ray.tMinCm + sums.nearDepthCm) * ShadowCentimetersToKilometers;
    texel.frontDepthKm = math::Max(0.0, front + map.depthBias);
    return texel;
}

// 맵의 가로줄 하나를 매질로 만든다. 여러 texel의 표본을 한 묶음에 담는다. 표본은 texel 순서라서
// 합은 하나만 들고 있으면 된다.
class ShadowRowTrace {
public:
    ShadowRowTrace(const VolumetricCloudLayer& layer, const VolumetricCloudShadowMap& map,
                   VolumetricCloudMedium& medium, Span<VolumetricCloudShadowTexel> out) noexcept
        : layer_(layer), map_(map), medium_(medium), out_(out) {
    }

    Result<void> Run(int32 row) noexcept {
        for (usize x = 0; x < out_.Size(); ++x) {
            ShadowRay ray;
            if (!BeginShadowRay(layer_, map_, IntVec2(static_cast<int32>(x), row), ray, out_[x])) {
                continue;
            }

            if (auto added = AddTexel(x, ray); !added) {
                return added;
            }
        }

        if (auto flushed = Flush(); !flushed) {
            return flushed;
        }

        FinishCurrent();
        return Result<void>::Success();
    }

private:
    static constexpr usize BatchCount = VolumetricCloudMedium::MaxPoints;

    // 표본 하나가 속한 texel과 그 광선이다.
    struct Target {
        usize texel = 0;
        ShadowRay ray;
    };

    Result<void> AddTexel(usize texel, const ShadowRay& ray) noexcept {
        // 표본이 하나도 없어도 texel의 값은 정해진다.
        if (!(ShadowFirstSample < map_.sampleCount)) {
            ShadowSums sums;
            sums.nearDepthCm = ShadowDefaultFarCm(map_);
            out_[texel] = FinishShadow(map_, ray, sums);
            return Result<void>::Success();
        }

        const double lengthCm = ray.tMaxCm - ray.tMinCm;
        for (double t = ShadowFirstSample; t < map_.sampleCount; t += 1.0) {
            const double sampleCm = lengthCm * (t / map_.sampleCount);
            points_[count_] = MakePoint(ray.onLayerCm + map_.traceDirection * sampleCm, sampleCm);
            targets_[count_] = {texel, ray};
            ++count_;
            if (count_ == BatchCount) {
                if (auto flushed = Flush(); !flushed) {
                    return flushed;
                }
            }
        }

        return Result<void>::Success();
    }

    VolumetricCloudMediumPoint MakePoint(const Vec3d& worldCm, double sampleCm) const noexcept {
        const double radiusKm =
            (worldCm * ShadowCentimetersToKilometers - layer_.centerKm).Length();
        VolumetricCloudMediumPoint point;
        point.worldCm = worldCm;
        point.shadowDistanceCm = sampleCm;
        point.altitudeCm = (radiusKm - layer_.planetRadiusKm) * ShadowKilometersToCentimeters;
        point.altitudeInLayerCm =
            (radiusKm - layer_.bottomRadiusKm) * ShadowKilometersToCentimeters;
        point.normAltitude = math::Clamp((radiusKm - layer_.bottomRadiusKm) /
                                             (layer_.topRadiusKm - layer_.bottomRadiusKm),
                                         0.0, 1.0);
        return point;
    }

    Result<void> Flush() noexcept {
        const usize count = count_;
        count_ = 0;
        if (count == 0) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < count; ++index) {
            values_[index] = VolumetricCloudMediumValue();
        }

        if (auto read = medium_.Sample(VolumetricCloudMediumUse::Extinction,
                                       Span<const VolumetricCloudMediumPoint>(points_, count),
                                       Span<VolumetricCloudMediumValue>(values_, count));
            !read) {
            return read;
        }

        for (usize index = 0; index < count; ++index) {
            const Target& target = targets_[index];
            if (!hasCurrent_ || current_.texel != target.texel) {
                FinishCurrent();
                current_ = target;
                sums_ = ShadowSums();
                sums_.nearDepthCm = ShadowDefaultFarCm(map_);
                hasCurrent_ = true;
            }

            const VolumetricCloudMediumValue& value = values_[index];
            if (value.conservativeDensity > 0.0) {
                const double sigma =
                    (ClampExtinction(value.extinction.x) + ClampExtinction(value.extinction.y) +
                     ClampExtinction(value.extinction.z)) /
                    3.0;
                AccumulateShadow(sums_, sigma, points_[index].shadowDistanceCm,
                                 target.ray.stepMeters);
            }
        }

        return Result<void>::Success();
    }

    // HLSL clamp처럼 NaN은 0이 된다.
    static double ClampExtinction(double value) noexcept {
        return value > 0.0 ? math::Min(value, ShadowMaxExtinction) : 0.0;
    }

    void FinishCurrent() noexcept {
        if (hasCurrent_) {
            out_[current_.texel] = FinishShadow(map_, current_.ray, sums_);
            hasCurrent_ = false;
        }
    }

    const VolumetricCloudLayer& layer_;
    const VolumetricCloudShadowMap& map_;
    VolumetricCloudMedium& medium_;
    Span<VolumetricCloudShadowTexel> out_;
    usize count_ = 0;
    bool hasCurrent_ = false;
    Target current_;
    ShadowSums sums_;
    VolumetricCloudMediumPoint points_[BatchCount];
    VolumetricCloudMediumValue values_[BatchCount];
    Target targets_[BatchCount];
};

} // namespace

VolumetricCloudShadowTexel
EvaluateVolumetricCloudShadowTexel(const VolumetricCloudLayer& layer,
                                   const VolumetricCloudShadowMap& map, const IntVec2& tracingTexel,
                                   VolumetricCloudShadowExtinction extinction,
                                   const void* context) noexcept {
    VolumetricCloudShadowTexel texel;
    ShadowRay ray;
    if (!BeginShadowRay(layer, map, tracingTexel, ray, texel)) {
        return texel;
    }

    ShadowSums sums;
    sums.nearDepthCm = ShadowDefaultFarCm(map);
    const double lengthCm = ray.tMaxCm - ray.tMinCm;
    for (double t = ShadowFirstSample; t < map.sampleCount; t += 1.0) {
        const double sampleCm = lengthCm * (t / map.sampleCount);
        double sigma = 0.0;
        if (extinction != nullptr) {
            sigma = math::Clamp(extinction(ray.onLayerCm + map.traceDirection * sampleCm, context),
                                0.0, ShadowMaxExtinction);
        }

        AccumulateShadow(sums, sigma, sampleCm, ray.stepMeters);
    }

    return FinishShadow(map, ray, sums);
}

Result<void> TraceVolumetricCloudShadowRow(const VolumetricCloudLayer& layer,
                                           const VolumetricCloudShadowMap& map, int32 row,
                                           VolumetricCloudMedium& medium,
                                           Span<VolumetricCloudShadowTexel> out) noexcept {
    ShadowRowTrace trace(layer, map, medium, out);
    return trace.Run(row);
}

IntVec2 VolumetricCloudShadowFilteredSize(const IntVec2& size) noexcept {
    return IntVec2(size.x / 2, size.y / 2);
}

VolumetricCloudShadowTexel
FilterVolumetricCloudShadowQuad(const VolumetricCloudShadowTexel (&quad)[4]) noexcept {
    double sum = 0.0;
    for (const VolumetricCloudShadowTexel& texel : quad) {
        sum += texel.frontDepthKm;
    }

    double deviation = 0.0;
    double meanExtinction = 0.0;
    double opticalDepth = 0.0;
    for (const VolumetricCloudShadowTexel& texel : quad) {
        deviation += math::Abs(texel.frontDepthKm - sum);
        meanExtinction += texel.meanExtinction;
        opticalDepth += texel.maxOpticalDepth;
    }

    // UE는 합을 Mean이라 부르고 합과의 거리 평균을 뺀다 — 깊이가 음수가 아니면 평균과 같다.
    VolumetricCloudShadowTexel result;
    result.frontDepthKm = sum - deviation * 0.25;
    result.meanExtinction = meanExtinction * 0.25;
    result.maxOpticalDepth = opticalDepth * 0.25;
    return result;
}

IntVec2 VolumetricCloudShadowTracingSource(const IntVec2& pixel, uint32 tracingScale) noexcept {
    const int32 scale = static_cast<int32>(math::Max(tracingScale, 1u));
    return IntVec2(pixel.x / scale, pixel.y / scale);
}

namespace {

bool ShadowSampleSizeValid(Span<const VolumetricCloudShadowTexel> texels,
                           const IntVec2& size) noexcept {
    return size.x > 0 && size.y > 0 &&
           texels.Size() >= static_cast<usize>(size.x) * static_cast<usize>(size.y);
}

// clip 위치의 맵 texel 좌표(texel 중심이 정수)다.
Vec2d ShadowTexelCoordinate(const Vec3d& clip, const IntVec2& size) noexcept {
    const double u = 0.5 + 0.5 * clip.x;
    const double v = 0.5 - 0.5 * clip.y;
    return Vec2d(u * static_cast<double>(size.x) - 0.5, v * static_cast<double>(size.y) - 0.5);
}

// texel 좌표(x, y)의 bilinear·clamp 보간이다(texel 중심 (i + 0.5) ÷ 크기).
VolumetricCloudShadowTexel ShadowFilterAt(Span<const VolumetricCloudShadowTexel> texels,
                                          const IntVec2& size, double x, double y) noexcept {
    const double x0 = platform::PlatformMath::Floor(x);
    const double y0 = platform::PlatformMath::Floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    auto at = [&](double column, double row) noexcept -> const VolumetricCloudShadowTexel& {
        const int32 cx =
            static_cast<int32>(math::Clamp(column, 0.0, static_cast<double>(size.x - 1)));
        const int32 cy = static_cast<int32>(math::Clamp(row, 0.0, static_cast<double>(size.y - 1)));
        return texels[static_cast<usize>(cy) * static_cast<usize>(size.x) + static_cast<usize>(cx)];
    };
    const VolumetricCloudShadowTexel top = ShadowLerpTexel(at(x0, y0), at(x0 + 1.0, y0), fx);
    const VolumetricCloudShadowTexel bottom =
        ShadowLerpTexel(at(x0, y0 + 1.0), at(x0 + 1.0, y0 + 1.0), fx);
    return ShadowLerpTexel(top, bottom, fy);
}

// 보간한 texel과 clip z의 광학 깊이다(UE GetCloudVolumetricShadow —
// VolumetricCloudCommon.ush:54–68).
double ShadowOpticalDepthOf(const VolumetricCloudShadowTexel& data, double z,
                            double farDepthKm) noexcept {
    const double sampleDepthKm = math::Clamp(1.0 - z, 0.0, 1.0) * farDepthKm;
    const double depth = data.meanExtinction * math::Max(0.0, sampleDepthKm - data.frontDepthKm) *
                         ShadowKilometersToMeters;
    return math::Min(data.maxOpticalDepth, depth);
}

// value 쪽 fp16 이웃이다: up이면 value 이상인 가장 작은 fp16, 아니면 value 이하인 가장 큰 fp16이다.
double ShadowHalfToward(double value, bool up) noexcept {
    constexpr uint16 SignBit = 0x8000u;
    constexpr uint16 MagnitudeMask = 0x7fffu;
    Float16 half = Float16::FromFloat(static_cast<float>(value));
    const double rounded = half.ToFloat();
    if (up ? rounded < value : rounded > value) {
        const bool negative = (half.bits & SignBit) != 0;
        if ((half.bits & MagnitudeMask) == 0) {
            half = Float16::FromBits(up ? uint16{1} : static_cast<uint16>(SignBit | 1u));
        } else if (up != negative) {
            half = Float16::FromBits(static_cast<uint16>(half.bits + 1u));
        } else {
            half = Float16::FromBits(static_cast<uint16>(half.bits - 1u));
        }
    }

    return half.ToFloat();
}

} // namespace

bool VolumetricCloudSkyAoWanted(const RenderSkyLightDesc& sky,
                                const VolumetricCloudSettings& settings) noexcept {
    return settings.skyAo && sky.present && sky.cloudAmbientOcclusion;
}

uint32 VolumetricCloudSkyAoResolution(const RenderSkyLightDesc& sky,
                                      const VolumetricCloudSettings& settings) noexcept {
    // UE는 float 곱을 int32로 버린다(:488).
    const float scaled = static_cast<float>(VolumetricCloudShadowBaseResolution) *
                         sky.cloudAmbientOcclusionMapResolutionScale;
    const uint32 resolution = static_cast<uint32>(scaled);
    return math::Min(resolution, settings.skyAoMaxResolution);
}

VolumetricCloudShadowMap VolumetricCloudSkyAoMapOf(const VolumetricCloudLayer& layer,
                                                   const RenderSkyLightDesc& sky,
                                                   const VolumetricCloudSettings& settings,
                                                   const Vec3d& cameraCm) noexcept {
    VolumetricCloudShadowMap map;
    map.resolution = VolumetricCloudSkyAoResolution(sky, settings);
    map.tracingResolution = map.resolution;
    map.strength = static_cast<double>(sky.cloudAmbientOcclusionStrength);
    map.sampleCount = static_cast<double>(settings.skyAoTraceSampleCount);

    // 기준점은 카메라 아래 행성 표면 점을 snap한 것이다(UE :1932–1940).
    const double snap =
        static_cast<double>(settings.skyAoSnapLength) * ShadowKilometersToCentimeters;
    const Vec3d centerCm = layer.centerKm * ShadowKilometersToCentimeters;
    const Vec3d planetUp = (cameraCm - centerCm).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    Vec3d anchor = centerCm + planetUp * (layer.planetRadiusKm * ShadowKilometersToCentimeters);
    anchor = Vec3d(ShadowSnapComponent(anchor.x, snap), ShadowSnapComponent(anchor.y, snap),
                   ShadowSnapComponent(anchor.z, snap));
    map.anchorCm = anchor;
    // 추적 방향은 층 중심 쪽(아래)이다(UE :1946–1947).
    map.traceDirection = (centerCm - anchor).NormalizedOr(Vec3d(0.0, 0.0, -1.0));
    const Vec3d& d = map.traceDirection;

    // 깊이 범위 = (층 바닥 고도 + 두께) + snap, far = 2 × 범위다(UE :1923–1927).
    const double depthRange =
        (layer.topRadiusKm - layer.planetRadiusKm) * ShadowKilometersToCentimeters + snap;
    const double farPlane = 2.0 * depthRange;
    map.farDepthKm = farPlane * ShadowCentimetersToKilometers;
    map.lightPositionCm = anchor - d * depthRange;

    // UE TLookAtMatrix(광원 위치, 기준점, up)·TReversedZOrthoMatrix(2R, 2R, 1/far,
    // 0)이다(:1949–1953 — 그림자 맵과 같은 식, pixel 격자 snap 없음).
    const Vec3d up = math::Abs(d.z) > VolumetricCloudShadowUpThreshold ? Vec3d(1.0, 0.0, 0.0)
                                                                       : Vec3d(0.0, 0.0, 1.0);
    const Vec3d zAxis = (anchor - map.lightPositionCm).NormalizedOr(d);
    const Vec3d xAxis = Cross(up, zAxis).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    const Vec3d yAxis = Cross(zAxis, xAxis);
    const Vec3d& eye = map.lightPositionCm;
    const Mat4d view = Mat4d::FromRows(
        Vec4d(xAxis.x, yAxis.x, zAxis.x, 0.0), Vec4d(xAxis.y, yAxis.y, zAxis.y, 0.0),
        Vec4d(xAxis.z, yAxis.z, zAxis.z, 0.0),
        Vec4d(-Dot(eye, xAxis), -Dot(eye, yAxis), -Dot(eye, zAxis), 1.0));
    const double width = 2.0 * static_cast<double>(sky.cloudAmbientOcclusionExtentKm) *
                         ShadowKilometersToCentimeters;
    const Mat4d projection =
        Mat4d::FromRows(Vec4d(1.0 / width, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0 / width, 0.0, 0.0),
                        Vec4d(0.0, 0.0, -1.0 / farPlane, 0.0), Vec4d(0.0, 0.0, 1.0, 1.0));
    map.worldToLightClip = view * projection;
    auto inverse = map.worldToLightClip.TryInverse();
    map.lightClipToWorld = inverse ? inverse.Value() : Mat4d::Identity();
    return map;
}

Vec3d VolumetricCloudSkyAoFilterDirection(uint32 index, double apertureScale) noexcept {
    if (index >= VolumetricCloudSkyAoFilterSampleCount) {
        return Vec3d(0.0, 0.0, 1.0);
    }

    // UE 루프는 U = 0.5 × 0.25에서 1씩 늘린다(가운데가 아니다 — :2300–2306).
    constexpr double Grid = static_cast<double>(VolumetricCloudSkyAoFilterGrid);
    constexpr double Start = 0.5 / Grid;
    const double u = Start + static_cast<double>(index / VolumetricCloudSkyAoFilterGrid);
    const double v = Start + static_cast<double>(index % VolumetricCloudSkyAoFilterGrid);
    const double phi = 2.0 * math::Pi<double> * (u / Grid);
    const double cosTheta = (1.0 - apertureScale) + apertureScale * (v / Grid);
    const double sinTheta = platform::PlatformMath::Sqrt(math::Max(0.0, 1.0 - cosTheta * cosTheta));
    return Vec3d(sinTheta * platform::PlatformMath::Cos(phi),
                 sinTheta * platform::PlatformMath::Sin(phi), cosTheta);
}

VolumetricCloudShadowTexel
FilterVolumetricCloudSkyAoTexel(Span<const VolumetricCloudShadowTexel> texels, const IntVec2& size,
                                const IntVec2& texel, const VolumetricCloudLayer& layer,
                                const RenderSkyLightDesc& sky) noexcept {
    VolumetricCloudShadowTexel result;
    if (!ShadowSampleSizeValid(texels, size)) {
        return result;
    }

    const double resolution = static_cast<double>(size.x);
    const double texelWorldSize = static_cast<double>(sky.cloudAmbientOcclusionExtentKm) *
                                  ShadowKilometersToCentimeters / resolution;
    const double startHeightCm =
        (layer.bottomRadiusKm - layer.planetRadiusKm) * ShadowKilometersToCentimeters;
    const double aperture = static_cast<double>(sky.cloudAmbientOcclusionApertureScale);
    const double centerU = (static_cast<double>(texel.x) + 0.5) / resolution;
    const double centerV = (static_cast<double>(texel.y) + 0.5) / resolution;
    double depthSum = 0.0;
    double extinctionSum = 0.0;
    double transmittanceSum = 0.0;
    for (uint32 index = 0; index < VolumetricCloudSkyAoFilterSampleCount; ++index) {
        const Vec3d direction = VolumetricCloudSkyAoFilterDirection(index, aperture);
        const double scale = startHeightCm / math::Max(VolumetricCloudSkyAoMinCosine, direction.z) /
                             texelWorldSize / resolution;
        const double u = centerU + direction.x * scale;
        const double v = centerV + direction.y * scale;
        const VolumetricCloudShadowTexel data =
            ShadowFilterAt(texels, size, u * resolution - 0.5, v * resolution - 0.5);
        depthSum += data.frontDepthKm;
        extinctionSum += data.meanExtinction;
        transmittanceSum += platform::PlatformMath::Exp(-data.maxOpticalDepth);
    }

    constexpr double Count = static_cast<double>(VolumetricCloudSkyAoFilterSampleCount);
    result.frontDepthKm = depthSum / Count;
    result.meanExtinction = extinctionSum / Count;
    result.maxOpticalDepth = transmittanceSum > 0.0
                                 ? -platform::PlatformMath::Log(transmittanceSum / Count)
                                 : VolumetricCloudSkyAoOpaqueOpticalDepth;
    return result;
}

VolumetricCloudSkyAoFilterConstants ComputeVolumetricCloudSkyAoFilterConstants(
    const VolumetricCloudLayer& layer, const RenderSkyLightDesc& sky, uint32 resolution) noexcept {
    VolumetricCloudSkyAoFilterConstants constants{};
    if (resolution == 0) {
        return constants;
    }

    // FilterVolumetricCloudSkyAoTexel의 오프셋 ÷ texel 세계 크기 ÷ 해상도를 한 곱으로 접는다.
    const double size = static_cast<double>(resolution);
    const double texelWorldSize = static_cast<double>(sky.cloudAmbientOcclusionExtentKm) *
                                  ShadowKilometersToCentimeters / size;
    const double startHeightCm =
        (layer.bottomRadiusKm - layer.planetRadiusKm) * ShadowKilometersToCentimeters;
    constants.skyAoFilter =
        ShadowFloat4(size, 1.0 / (texelWorldSize * size), startHeightCm,
                     static_cast<double>(sky.cloudAmbientOcclusionApertureScale));
    return constants;
}

double SampleVolumetricCloudShadow(Span<const VolumetricCloudShadowTexel> texels,
                                   const IntVec2& size, const Mat4d& worldToLightClip,
                                   double farDepthKm, const Vec3d& position,
                                   double* opticalDepth) noexcept {
    if (opticalDepth != nullptr) {
        *opticalDepth = 0.0;
    }

    if (!ShadowSampleSizeValid(texels, size)) {
        return 1.0;
    }

    double z = 0.0;
    const Vec2d coordinate =
        ShadowTexelCoordinate(ShadowProject(worldToLightClip, position, z), size);
    const double depth = ShadowOpticalDepthOf(
        ShadowFilterAt(texels, size, coordinate.x, coordinate.y), z, farDepthKm);
    if (opticalDepth != nullptr) {
        *opticalDepth = depth;
    }

    return math::Clamp(platform::PlatformMath::Exp(-depth), 0.0, 1.0);
}

double SampleVolumetricCloudShadowBound(Span<const VolumetricCloudShadowTexel> texels,
                                        const IntVec2& size, const Mat4d& worldToLightClip,
                                        double farDepthKm, const Vec3d& position,
                                        VolumetricCloudShadowBound bound) noexcept {
    double result = 1.0;
    if (ShadowSampleSizeValid(texels, size)) {
        double z = 0.0;
        const Vec2d coordinate =
            ShadowTexelCoordinate(ShadowProject(worldToLightClip, position, z), size);
        const bool upper = bound == VolumetricCloudShadowBound::Upper;
        constexpr double Shift = VolumetricCloudShadowFilterSubtexel;
        const Vec2d offsets[] = {Vec2d(0.0, 0.0), Vec2d(-Shift, -Shift), Vec2d(Shift, -Shift),
                                 Vec2d(-Shift, Shift), Vec2d(Shift, Shift)};
        bool first = true;
        for (const Vec2d& offset : offsets) {
            VolumetricCloudShadowTexel data =
                ShadowFilterAt(texels, size, coordinate.x + offset.x, coordinate.y + offset.y);
            // 앞 깊이가 크면 광학 깊이가 작고, 평균 소멸·최대 광학 깊이가 크면 크다.
            data.frontDepthKm = ShadowHalfToward(data.frontDepthKm, upper);
            data.meanExtinction = ShadowHalfToward(data.meanExtinction, !upper);
            data.maxOpticalDepth = ShadowHalfToward(data.maxOpticalDepth, !upper);
            const double transmittance = math::Clamp(
                platform::PlatformMath::Exp(-ShadowOpticalDepthOf(data, z, farDepthKm)), 0.0, 1.0);
            result = first ? transmittance
                           : (upper ? math::Max(result, transmittance)
                                    : math::Min(result, transmittance));
            first = false;
        }
    }

    return result;
}

} // namespace rocks::render
