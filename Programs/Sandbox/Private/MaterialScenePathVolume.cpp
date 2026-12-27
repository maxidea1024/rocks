#include "MaterialScenePathVolume.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathTracingReference.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

// 안개의 바닥이다. 스스로 빛나고(M_UnlitConstant) 아래의 안개에 그림자를 드리운다.
const PathTranslucencyBox FogBoxes[] = {
    {Vec3d(0.0, 0.0, -20.0), Vec3d(200.0, 200.0, 20.0), PathTranslucencyMaterial::UnlitConstant}};
const Vec3d FogFloorEmissive(0.25, 0.5, 0.75);
constexpr float FogDensityClamp = 2.0f;
constexpr double FogRadius = 1500.0;
constexpr float FogLightIntensity = 1.5f;

// 카메라의 왼쪽 위에 뜬 판이다. 둘째 해가 카메라 쪽 면을 비춘다.
const PathTranslucencyBox AirBoxes[] = {
    {Vec3d(-182.0, 4.0, 432.0), Vec3d::Splat(40.0), PathTranslucencyMaterial::LitConstant}};
constexpr double AirPitch = 25.0;
constexpr double AirYaw = -38.0;
constexpr double AirSunSine = 0.13;
constexpr uint32 AirLights = 2;
constexpr double PlanetRadius = 6360.0;
constexpr double Kilometer = 1.0e5;

// 매질이 고른 얇은 구름 층이다. M_VolumeConstant의 값을 km로 옮긴 것이다.
constexpr double CloudBottom = 2.0;
constexpr double CloudHeight = 0.2;
constexpr double CloudExtinction = 2.0;
const Vec3d CloudAlbedo(0.8, 0.6, 0.4);
const Vec3d CloudEmission(2.0, 0.0, 0.0);
constexpr uint32 CloudSegments = 3;
constexpr uint32 CloudSegmentSteps = 24;
constexpr int32 CloudMapResolution = 32;
constexpr int32 CloudMapSamples = 16;

constexpr uint32 VolumePixelStep = 2;
constexpr double VolumeFloor = 0.02;
constexpr uint32 VolumeSteps = 96;
constexpr uint32 VolumeLightSteps = 32;
// 판에서 이만큼(cm) 안을 지나는 광선은 픽셀 필터가 판과 섞을 수 있다.
constexpr double VolumeBoxMargin = 12.0;
constexpr double VolumeAverageTolerance = 0.04;
constexpr uint32 VolumeMinimumPixels = 40;
constexpr uint32 VolumeGroups = 5;
// 해의 원반의 안쪽과, 둘레에서 견주지 않는 각의 코사인이다. 원반은 7.5도다.
constexpr double DiscInside = 0.9947;
constexpr double DiscAround = 0.978;
// 지평선 가까이는 광선이 땅에 닿는다. 그 위를 셋으로 나눈다.
constexpr double LowestSine = 0.05;
constexpr double LowBand = 0.35;
constexpr double HighBand = 0.65;

double RayleighPhaseOf(double cosine) noexcept {
    return 3.0 / (16.0 * math::Pi<double>)*(1.0 + cosine * cosine);
}

// cosine은 햇빛이 가던 방향과 눈으로 가는 방향 사이의 각이다.
double GreensteinPhaseOf(double g, double cosine) noexcept {
    const double base = 1.0 + g * g - 2.0 * g * cosine;
    return (1.0 - g * g) / (4.0 * math::Pi<double> * base * math::Sqrt(base));
}

Vec3d Passed(const Vec3d& depth) noexcept {
    return Vec3d(PlatformMath::Exp(-depth.x), PlatformMath::Exp(-depth.y),
                 PlatformMath::Exp(-depth.z));
}

// 안개의 상자와 밀도다. 높이는 world다.
class FogReference {
public:
    FogReference(const render::RenderHeightFogDesc& fog, const Vec3d& camera) noexcept
        : fog_(fog), camera_(camera) {
        for (uint32 layer = 0; layer < 2; ++layer) {
            const double extinction = 0.5 * fog.density[layer];
            const double thinning = PlatformMath::Log2(extinction / 1.0e-6) /
                                    static_cast<double>(fog.heightFalloff[layer]);
            bottom_ = math::Min(bottom_, fog.height[layer] - FogRadius);
            top_ = math::Max(top_, fog.height[layer] + math::Min(FogRadius, thinning));
        }
    }

    double ExtinctionAt(double height) const noexcept {
        double sum = 0.0;
        for (uint32 layer = 0; layer < 2; ++layer) {
            const double falling = (height - fog_.height[layer]) * fog_.heightFalloff[layer];
            const double densest = PlatformMath::Log2(static_cast<double>(FogDensityClamp));
            sum +=
                0.5 * fog_.density[layer] * PlatformMath::Pow(2.0, -math::Max(falling, -densest));
        }

        return sum;
    }

    // 안개 안에서 떠난 광선이 안개를 나가는 거리다.
    double ExitOf(const Vec3d& start, const Vec3d& direction) const noexcept {
        const double edge = direction.z > 0.0 ? top_ : bottom_;
        const double vertical = (edge - start.z) / direction.z;
        const Vec3d offset = start - camera_;
        const double across = direction.x * direction.x + direction.y * direction.y;
        const double toward = offset.x * direction.x + offset.y * direction.y;
        const double outside = offset.x * offset.x + offset.y * offset.y - FogRadius * FogRadius;
        const double side = (math::Sqrt(toward * toward - across * outside) - toward) / across;
        return math::Min(vertical, side);
    }

    double DepthTo(const Vec3d& start, const Vec3d& direction, double reach) const noexcept {
        double sum = 0.0;
        for (uint32 step = 0; step < VolumeLightSteps; ++step) {
            const double along = reach * (step + 0.5) / VolumeLightSteps;
            sum += ExtinctionAt(start.z + direction.z * along);
        }

        return sum * reach / VolumeLightSteps;
    }

private:
    render::RenderHeightFogDesc fog_;
    Vec3d camera_;
    double bottom_ = 1.0e9;
    double top_ = -1.0e9;
};

struct FogAnswer {
    Vec3d color;
    // 0은 바닥, 1은 햇빛이 드는 안개, 2는 바닥의 그늘을 지나는 안개다.
    uint32 group = 0;
};

FogAnswer FogAlong(const FogReference& fog, const render::RenderHeightFogDesc& desc,
                   const render::RenderLightDesc& sun, const Vec3d& start,
                   const Vec3d& direction) noexcept {
    const PathTranslucencyBox& floor = FogBoxes[0];
    const PathBoxFace face = EnterPathBox(floor, start, direction, 0.0);
    const double exit = fog.ExitOf(start, direction);
    const double reach = face.distance > 0.0 ? math::Min(face.distance, exit) : exit;
    const double width = reach / VolumeSteps;
    const double phase =
        GreensteinPhaseOf(desc.volumetricFogScatteringDistribution,
                          -(sun.direction.x * -direction.x + sun.direction.y * -direction.y +
                            sun.direction.z * -direction.z));
    double passed = 1.0;
    double scattered = 0.0;
    uint32 shaded = 0;
    for (uint32 step = 0; step < VolumeSteps; ++step) {
        const Vec3d place = start + direction * ((step + 0.5) * width);
        const double extinction = fog.ExtinctionAt(place.z);
        const double half = PlatformMath::Exp(-0.5 * width * extinction);
        passed *= half;
        if (EnterPathBox(floor, place, sun.direction, 0.0).distance >= 0.0) {
            ++shaded;
        } else {
            const double toSun =
                fog.DepthTo(place, sun.direction, fog.ExitOf(place, sun.direction));
            scattered += passed * extinction * width * PlatformMath::Exp(-toSun);
        }

        passed *= half;
    }

    FogAnswer answer;
    answer.color = desc.volumetricFogAlbedo * sun.color * (scattered * phase * FogLightIntensity);
    if (face.distance > 0.0) {
        answer.color = answer.color + FogFloorEmissive * passed;
    } else {
        answer.group = shaded > 0 ? 2 : 1;
    }

    return answer;
}

// 대기의 밀도와 두께다. 위치는 행성의 중심에서 잰 km다.
class AirReference {
public:
    explicit AirReference(const render::RenderSkyAtmosphereDesc& air) noexcept : air_(air) {
    }

    // Rayleigh, Mie, 오존의 밀도다.
    Vec3d DensityAt(const Vec3d& place) const noexcept {
        const double altitude = math::Max(place.Length() - PlanetRadius, 0.0);
        const bool low = altitude < air_.absorptionDensity0LayerWidth;
        const double slope =
            low ? air_.absorptionDensity0LinearTerm : air_.absorptionDensity1LinearTerm;
        const double level =
            low ? air_.absorptionDensity0ConstantTerm : air_.absorptionDensity1ConstantTerm;
        return Vec3d(PlatformMath::Exp(altitude * air_.rayleighDensityExpScale),
                     PlatformMath::Exp(altitude * air_.mieDensityExpScale),
                     math::Clamp(slope * altitude + level, 0.0, 1.0));
    }

    Vec3d ExtinctionOf(const Vec3d& density) const noexcept {
        return air_.rayleighScattering * density.x + air_.mieExtinction * density.y +
               air_.absorptionExtinction * density.z;
    }

    // 위로 가는 광선이 대기를 나가는 거리다.
    double ExitOf(const Vec3d& start, const Vec3d& direction) const noexcept {
        const double toward = Dot(start, direction);
        const double top = air_.topRadiusKm;
        return math::Sqrt(toward * toward - start.LengthSquared() + top * top) - toward;
    }

    // 대기의 끝까지의 두께다. 짙은 시작 쪽을 잘게 나눈다.
    Vec3d DepthOut(const Vec3d& start, const Vec3d& direction) const noexcept {
        const double reach = ExitOf(start, direction);
        Vec3d sum;
        for (uint32 step = 0; step < VolumeLightSteps; ++step) {
            const double part = (step + 0.5) / VolumeLightSteps;
            sum = sum + ExtinctionOf(DensityAt(start + direction * (reach * part * part))) *
                            (2.0 * part * reach / VolumeLightSteps);
        }

        return sum;
    }

private:
    render::RenderSkyAtmosphereDesc air_;
};

// 고도가 같은 구까지의 거리다. 광선은 위로 가고, 이미 지났으면 0이다.
double DistanceToAltitude(const Vec3d& start, const Vec3d& direction, double altitude) noexcept {
    const double radius = PlanetRadius + altitude;
    const double inside = radius * radius - start.LengthSquared();
    if (inside <= 0.0) {
        return 0.0;
    }

    const double toward = Dot(start, direction);
    return math::Sqrt(toward * toward + inside) - toward;
}

// 위로 가는 광선이 구름 층을 지난 비율이다. 구름이 없는 내용이면 1이다.
double PassedClouds(bool clouds, const Vec3d& start, const Vec3d& direction) noexcept {
    return clouds ? PlatformMath::Exp(
                        CloudExtinction *
                        (DistanceToAltitude(start, direction, CloudBottom) -
                         DistanceToAltitude(start, direction, CloudBottom + CloudHeight)))
                  : 1.0;
}

Vec3d PlanetPlace(const Vec3d& world) noexcept {
    return world * (1.0 / Kilometer) + Vec3d(0.0, 0.0, PlanetRadius);
}

// 두 해가 한 번 산란한 빛과, 대기를 다 지난 비율이다. 구름이 있으면 광선을 층의 앞과 안과 뒤로
// 나누어 더한다.
Vec3d AirAlong(const AirReference& air, const render::RenderSkyAtmosphereDesc& desc, bool clouds,
               const Vec3d& start, const Vec3d& direction, Vec3d& passed) noexcept {
    const double ends[CloudSegments] = {
        clouds ? DistanceToAltitude(start, direction, CloudBottom) : 0.0,
        clouds ? DistanceToAltitude(start, direction, CloudBottom + CloudHeight) : 0.0,
        air.ExitOf(start, direction)};
    const uint32 steps = clouds ? CloudSegmentSteps : VolumeSteps;
    Vec3d color;
    passed = Vec3d::Splat(1.0);
    render::RenderLightDesc lights[AirLights];
    for (uint32 light = 0; light < AirLights; ++light) {
        lights[light] = PathVolumeLight(PathTracingSceneContent::Atmosphere, light);
    }

    for (uint32 index = clouds ? 0 : (CloudSegments - 1) * steps; index < CloudSegments * steps;
         ++index) {
        const uint32 segment = index / steps;
        const bool cloudy = segment == 1;
        const double from = segment > 0 ? ends[segment - 1] : 0.0;
        const double reach = ends[segment] - from;
        const double part = (index % steps + 0.5) / steps;
        const double width = 2.0 * part * reach / steps;
        const Vec3d place = start + direction * (from + reach * part * part);
        const Vec3d density = air.DensityAt(place);
        const Vec3d half =
            Passed((air.ExtinctionOf(density) + Vec3d::Splat(cloudy ? CloudExtinction : 0.0)) *
                   (0.5 * width));
        passed = passed * half;
        if (cloudy) {
            color = color + passed * CloudEmission * width;
        }

        for (const render::RenderLightDesc& light : lights) {
            const double cosine = Dot(light.direction, direction);
            // 구름의 위상 함수는 등방이다.
            const Vec3d scattering =
                desc.rayleighScattering * (density.x * RayleighPhaseOf(cosine)) +
                desc.mieScattering * (density.y * GreensteinPhaseOf(desc.miePhaseG, cosine)) +
                CloudAlbedo * (cloudy ? CloudExtinction / (4.0 * math::Pi<double>) : 0.0);
            color = color + passed * scattering * light.color *
                                Passed(air.DepthOut(place, light.direction)) *
                                (PassedClouds(clouds, place, light.direction) * width);
        }

        passed = passed * half;
    }

    return color;
}

struct AirAnswer {
    Vec3d color;
    // 0은 판, 1은 해의 원반, 2–4는 낮은 하늘부터다. VolumeGroups이면 견주지 않는다.
    uint32 group = VolumeGroups;
};

AirAnswer AirPixel(const AirReference& air, const render::RenderSkyAtmosphereDesc& desc,
                   bool clouds, const RadiaCameraRays& rays, const Vec3d& camera, uint32 column,
                   uint32 row) noexcept {
    const PathTranslucencyBox& plate = AirBoxes[0];
    const Vec3d direction = rays.DirectionOf(column, row);
    AirAnswer answer;
    const PathBoxFace face = EnterPathBox(plate, camera, direction, 0.0);
    if (face.distance > 0.0) {
        const Vec3d position = camera + direction * face.distance;
        const render::RenderLightDesc sun = PathVolumeLight(PathTracingSceneContent::Atmosphere, 1);
        Vec3d normal;
        const double side = direction[face.axis] < 0.0 ? 1.0 : -1.0;
        normal = Vec3d(face.axis == 0 ? side : 0.0, face.axis == 1 ? side : 0.0,
                       face.axis == 2 ? side : 0.0);
        if (PathBoxFillsPixel(plate, rays, camera, column, row, face.axis) &&
            Dot(normal, sun.direction) > 0.0) {
            const PathReferenceSurface surface{position, normal, direction * -1.0};
            answer.color = Vec3d::Splat(radia_test::RadiaSceneEmissive) +
                           PathReferenceLight(surface, sun) *
                               Passed(air.DepthOut(PlanetPlace(position), sun.direction)) *
                               PassedClouds(clouds, PlanetPlace(position), sun.direction);
            answer.group = 0;
        }

        return answer;
    }

    const render::RenderLightDesc first = PathVolumeLight(PathTracingSceneContent::Atmosphere, 0);
    const double toDisc = Dot(direction, first.direction);
    const bool besideDisc = toDisc <= DiscInside && toDisc > DiscAround;
    if (direction.z < LowestSine || besideDisc ||
        EnterPathBox(plate, camera, direction, VolumeBoxMargin).distance >= 0.0) {
        return answer;
    }

    Vec3d passed;
    answer.color = AirAlong(air, desc, clouds, PlanetPlace(camera), direction, passed);
    if (toDisc > DiscInside) {
        const double solidAngle =
            2.0 * math::Pi<double> * (1.0 - math::Sqrt(1.0 - AirSunSine * AirSunSine));
        answer.color = answer.color + first.color * passed * (1.0 / solidAngle);
        answer.group = 1;
    } else {
        answer.group = direction.z < LowBand ? 2 : (direction.z < HighBand ? 3 : 4);
    }

    return answer;
}

constexpr const char* FogGroupNames[VolumeGroups] = {"floor", "lit fog", "shaded fog", "", ""};
constexpr const char* AirGroupNames[VolumeGroups] = {"plate", "sun disc", "low sky", "middle sky",
                                                     "high sky"};

} // namespace

bool PathSceneHasFog(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Fog ||
           content == PathTracingSceneContent::MarchedFog;
}

bool PathSceneHasAtmosphere(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Atmosphere || PathSceneHasClouds(content);
}

bool PathSceneHasClouds(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Clouds;
}

render::RenderHeightFogDesc PathSceneFog(PathTracingSceneContent content) noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = PathSceneHasFog(content);
    fog.volumetricFog = true;
    fog.density[0] = 2.0e-3f;
    fog.density[1] = 4.0e-4f;
    fog.heightFalloff[0] = 3.0e-3f;
    fog.heightFalloff[1] = 1.0e-3f;
    fog.height[1] = 100.0;
    fog.volumetricFogDistance = static_cast<float>(FogRadius);
    fog.volumetricFogAlbedo = Vec3d(0.9, 0.7, 0.4);
    fog.volumetricFogScatteringDistribution = 0.4f;
    return fog;
}

render::RenderSkyAtmosphereDesc PathSceneAtmosphere(PathTracingSceneContent content) noexcept {
    render::RenderSkyAtmosphereDesc air;
    air.present = PathSceneHasAtmosphere(content);
    air.bottomRadiusKm = static_cast<float>(PlanetRadius);
    air.topRadiusKm = static_cast<float>(PlanetRadius + 60.0);
    air.planetCenterKm = Vec3d(0.0, 0.0, -PlanetRadius);
    air.groundAlbedo = Vec3d::Splat(0.4);
    air.rayleighScattering = Vec3d(0.0058, 0.0136, 0.0331);
    air.mieScattering = Vec3d::Splat(0.004);
    air.mieAbsorption = Vec3d::Splat(0.0004);
    air.mieExtinction = Vec3d::Splat(0.0044);
    air.miePhaseG = 0.5f;
    air.absorptionExtinction = Vec3d(0.00065, 0.00188, 0.00008);
    air.absorptionDensity0LayerWidth = 25.0f;
    air.absorptionDensity0LinearTerm = 1.0f / 15.0f;
    air.absorptionDensity0ConstantTerm = -2.0f / 3.0f;
    air.absorptionDensity1LinearTerm = -1.0f / 15.0f;
    air.absorptionDensity1ConstantTerm = 8.0f / 3.0f;
    return air;
}

render::RenderVolumetricCloudDesc PathSceneClouds(PathTracingSceneContent content,
                                                  render::RenderMaterialId material) noexcept {
    render::RenderVolumetricCloudDesc clouds;
    clouds.present = PathSceneHasClouds(content);
    clouds.layerBottomAltitudeKm = static_cast<float>(CloudBottom);
    clouds.layerHeightKm = static_cast<float>(CloudHeight);
    clouds.material = material;
    return clouds;
}

Span<const PathTranslucencyBox> PathVolumeBoxes(PathTracingSceneContent content) noexcept {
    return PathSceneHasFog(content) ? Span<const PathTranslucencyBox>(FogBoxes)
                                    : Span<const PathTranslucencyBox>(AirBoxes);
}

render::RenderLightDesc PathVolumeLight(PathTracingSceneContent content, uint32 light) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.castShadows = true;
    desc.castVolumetricShadow = true;
    if (PathSceneHasFog(content)) {
        desc.direction = radia_test::RadiaSceneToSun();
        desc.color = Vec3d(6.0, 5.0, 4.0);
        desc.volumetricScatteringIntensity = FogLightIntensity;
    } else if (light == 0) {
        // 카메라가 보는 해다.
        desc.direction = Vec3d(0.72, -0.26, 0.6434283).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.color = Vec3d(20.0, 18.0, 16.0);
        desc.sourceRadius = static_cast<float>(AirSunSine);
        desc.atmosphereSunLightIndex = 0;
    } else {
        // 판의 앞면을 비추는 카메라 뒤의 해다. 낮아서 대기를 오래 지난다.
        desc.direction = Vec3d(-0.72, 0.64, 0.28).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.color = Vec3d(10.0, 10.0, 10.0);
        desc.sourceRadius = 0.02f;
        desc.atmosphereSunLightIndex = 1;
        // 판을 비추는 해는 구름 그림자도 드리운다.
        desc.castCloudShadows = true;
    }

    return desc;
}

void SetPathVolumeView(PathTracingSceneContent content, render::ViewDesc& view) noexcept {
    if (PathSceneHasAtmosphere(content)) {
        view.cameraRotation = Rotator<double>(AirPitch, AirYaw, 0.0);
        view.post.pathTracing.referenceAtmosphere = true;
    }
}

void SetPathVolumeSettings(PathTracingSceneContent content,
                           render::PathTracingSystemSettings& settings) noexcept {
    if (PathSceneHasFog(content)) {
        settings.fogDensityClamp = FogDensityClamp;
        settings.analyticTransmittance = content == PathTracingSceneContent::Fog;
    } else if (PathSceneHasClouds(content)) {
        settings.cloudMapResolution = CloudMapResolution;
        settings.cloudMapSamples = CloudMapSamples;
    }
}

void CheckPathVolume(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const bool foggy = PathSceneHasFog(content);
    const bool clouds = PathSceneHasClouds(content);
    const render::RenderHeightFogDesc fogDesc = PathSceneFog(PathTracingSceneContent::Fog);
    const render::RenderSkyAtmosphereDesc airDesc =
        PathSceneAtmosphere(PathTracingSceneContent::Atmosphere);
    const FogReference fog(fogDesc, start);
    const AirReference air(airDesc);
    const render::RenderLightDesc sun = PathVolumeLight(PathTracingSceneContent::Fog, 0);
    RadiaFaceSum groups[VolumeGroups];
    for (uint32 row = 0; row < height; row += VolumePixelStep) {
        for (uint32 column = 0; column < width; column += VolumePixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            uint32 group = VolumeGroups;
            Vec3d expected;
            if (foggy) {
                const PathTranslucencyBox& floor = FogBoxes[0];
                const PathBoxFace face = EnterPathBox(floor, start, direction, 0.0);
                const bool clear =
                    face.distance > 0.0
                        ? PathBoxFillsPixel(floor, rays, start, column, row, face.axis)
                        : EnterPathBox(floor, start, direction, VolumeBoxMargin).distance < 0.0;
                if (clear) {
                    const FogAnswer answer = FogAlong(fog, fogDesc, sun, start, direction);
                    expected = answer.color;
                    group = answer.group;
                }
            } else {
                const AirAnswer answer = AirPixel(air, airDesc, clouds, rays, start, column, row);
                expected = answer.color;
                group = answer.group;
            }

            if (group < VolumeGroups) {
                const usize index = static_cast<usize>(row) * width + column;
                groups[group].Add(PixelColor(run.Of(PathTracingSceneImage::Full), index), expected);
            }
        }
    }

    const uint32 count = foggy ? 3 : VolumeGroups;
    bool enough = true;
    bool right = true;
    for (uint32 group = 0; group < count; ++group) {
        const Vec3d value = groups[group].AverageValue();
        const Vec3d expected = groups[group].AverageExpected();
        const double error = LargestRelativeError(value, expected, VolumeFloor);
        printf("        %s: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), "
               "error %.4f\n",
               (foggy ? FogGroupNames : AirGroupNames)[group], groups[group].count, value.x,
               value.y, value.z, expected.x, expected.y, expected.z, error);
        enough = enough && groups[group].count >= VolumeMinimumPixels;
        right = right && error <= VolumeAverageTolerance;
    }

    check(enough, "scene PA shows every part of the volume");
    check(right, foggy    ? "scene PA fog scatters the sun and dims what lies behind it"
                 : clouds ? "scene PA clouds glow, scatter both suns and shade what lies below"
                          : "scene PA the atmosphere scatters and dims the light of both suns");
}

} // namespace sandbox
