#include "MaterialScenePathVolumeLit.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathFog.h"
#include "MaterialScenePathTracingReference.h"
#include "MaterialScenePathVolume.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

constexpr uint32 LitFogLights = 2;
// M_UnlitConstant의 값이다.
const Vec3d LitFogFloorEmissive(0.25, 0.5, 0.75);
constexpr uint32 LitFogPixelStep = 4;
constexpr uint32 LitFogSteps = 768;
constexpr uint32 LitFogLightSteps = 8;
// 광원의 가운데에서 이만큼(cm) 안을 지나는 광선은 광원의 크기가 답을 바꾼다. 바닥의 둘레도 같다.
constexpr double LitFogMargin = 12.0;
constexpr double LitFogFloorValue = 0.02;
constexpr uint32 LitFogMinimumPixels = 40;
constexpr uint32 LitFogGroups = 2;
constexpr const char* LitFogGroupNames[LitFogGroups] = {"floor", "lit fog"};
// 표본 64개의 평균 오차는 광원을 고르면 6%쯤, 고르지 않으면 16%쯤이다. 묶음의 평균은 1%와 4%다.
constexpr double LitFogPixelError = 0.1;
constexpr double LitFogAverageTolerance = 0.05;
constexpr double LitFogUnsampledTolerance = 0.15;

// 판 둘은 모든 방향의 빛을 고르게 받는 것과, 법선 쪽의 빛을 더 받는 것이다.
constexpr uint32 LitPlateNonDirectional = 1;
constexpr uint32 LitPlateDirectional = 2;
const PathTranslucencyBox LitPlateBoxes[] = {
    {Vec3d(0.0, 0.0, -20.0), Vec3d(400.0, 400.0, 20.0), PathTranslucencyMaterial::LitConstant},
    {Vec3d(130.0, 150.0, 100.0), Vec3d(150.0, 130.0, 2.0),
     PathTranslucencyMaterial::VolumeLitNonDirectional},
    {Vec3d(-30.0, -130.0, 100.0), Vec3d(150.0, 110.0, 2.0),
     PathTranslucencyMaterial::VolumeLitDirectional}};
// M_TranslucentVolume*의 값이다.
constexpr double LitPlateColor = 0.6;
constexpr double LitPlateOpacity = 0.5;
constexpr uint32 LitPlatePixelStep = 2;
// 판의 그림자의 경계와 픽셀 필터보다 넓다(cm).
constexpr double LitPlateMargin = 15.0;
constexpr double LitPlateFloorValue = 0.05;
constexpr double LitPlateTolerance = 0.03;
constexpr uint32 LitPlateMinimumPixels = 40;

enum LitPlateGroup : uint32 {
    OpenFloor,
    ShadedFloor,
    NonDirectionalPlate,
    DirectionalPlate,
    LitPlateGroups
};

constexpr const char* LitPlateGroupNames[LitPlateGroups] = {
    "open floor", "shaded floor", "non-directional plate", "directional plate"};

// place에 닿는 광원의 색과 거리² ÷ 감쇠다. 그림자와 안개는 곱하지 않는다.
double LitFogReach(const render::RenderLightDesc& light, const Vec3d& toLight,
                   const Vec3d& direction) noexcept {
    const double squared = toLight.LengthSquared();
    const double radius = light.attenuationRadius;
    const double window = math::Clamp(1.0 - math::Square(squared / (radius * radius)), 0.0, 1.0);
    double reach = window * window / squared;
    if (light.kind == render::RenderLightKind::Spot) {
        const double cone = math::Clamp((Dot(direction, light.direction) - light.cosOuterCone) *
                                            light.invCosConeDifference,
                                        0.0, 1.0);
        reach *= cone * cone;
    }

    return reach;
}

struct LitFogAnswer {
    Vec3d color;
    // LitFogGroups이면 견주지 않는다.
    uint32 group = LitFogGroups;
};

LitFogAnswer LitFogAlong(PathTracingSceneContent content, const RadiaCameraRays& rays,
                         const Vec3d& start, uint32 column, uint32 row) noexcept {
    const Vec3d direction = rays.DirectionOf(column, row);
    const PathTranslucencyBox& floor = PathVolumeBoxes(content)[0];
    const PathBoxFace face = EnterPathBox(floor, start, direction, 0.0);
    const bool onFloor = face.distance > 0.0;
    LitFogAnswer answer;
    const bool clear = onFloor ? PathBoxFillsPixel(floor, rays, start, column, row, face.axis)
                               : EnterPathBox(floor, start, direction, LitFogMargin).distance < 0.0;
    if (!clear) {
        return answer;
    }

    const render::RenderHeightFogDesc desc = PathSceneFog(content);
    const PathFogReference fog(desc, start);
    const double exit = fog.ExitOf(start, direction);
    const double reach = onFloor ? math::Min(face.distance, exit) : exit;
    render::RenderLightDesc lights[LitFogLights];
    for (uint32 light = 0; light < LitFogLights; ++light) {
        lights[light] = PathVolumeLitLight(content, light);
        const Vec3d offset = lights[light].position - start;
        const double nearest = math::Clamp(Dot(offset, direction), 0.0, reach);
        if ((offset - direction * nearest).Length() < LitFogMargin) {
            return answer;
        }
    }

    const double width = reach / LitFogSteps;
    double passed = 1.0;
    Vec3d scattered;
    for (uint32 step = 0; step < LitFogSteps; ++step) {
        const Vec3d place = start + direction * ((step + 0.5) * width);
        const double extinction = fog.ExtinctionAt(place.z);
        const double half = PlatformMath::Exp(-0.5 * width * extinction);
        passed *= half;
        for (const render::RenderLightDesc& light : lights) {
            const Vec3d toLight = light.position - place;
            const double distance = toLight.Length();
            const Vec3d toward = toLight * (1.0 / distance);
            const double lit = LitFogReach(light, toLight, toward);
            const double blocked = EnterPathBox(floor, place, toward, 0.0).distance;
            if (lit > 0.0 && (blocked < 0.0 || blocked > distance)) {
                const double phase = PathGreensteinPhase(desc.volumetricFogScatteringDistribution,
                                                         Dot(toward, direction));
                const double depth = fog.DepthTo(place, toward, distance, LitFogLightSteps);
                scattered = scattered + light.color * (passed * extinction * width * lit * phase *
                                                       PlatformMath::Exp(-depth));
            }
        }

        passed *= half;
    }

    answer.color =
        desc.volumetricFogAlbedo * scattered + LitFogFloorEmissive * (onFloor ? passed : 0.0);
    answer.group = onFloor ? 0 : 1;
    return answer;
}

// 광선이 판을 지나는가다. 가장자리에서 가까우면 Unknown이다.
enum class LitPlateCrossing : uint8 {
    Misses,
    Crosses,
    Unknown
};

LitPlateCrossing LitPlateCrossingOf(uint32 plate, const Vec3d& start,
                                    const Vec3d& direction) noexcept {
    const PathTranslucencyBox& box = LitPlateBoxes[plate];
    PathTranslucencyBox inner = box;
    // 두께는 줄이지 않는다.
    inner.half = Vec3d(box.half.x - LitPlateMargin, box.half.y - LitPlateMargin, box.half.z);
    LitPlateCrossing crossing = LitPlateCrossing::Unknown;
    if (EnterPathBox(inner, start, direction, 0.0).distance >= 0.0) {
        crossing = LitPlateCrossing::Crosses;
    } else if (EnterPathBox(box, start, direction, LitPlateMargin).distance < 0.0) {
        crossing = LitPlateCrossing::Misses;
    }

    return crossing;
}

// 판의 윗면이 cosine 쪽에서 온 빛을 받는 비율이다. 방향성 1의 lobe는 법선에서 120도까지 코사인에
// 비례해 받는다.
double LitPlateLobe(uint32 plate, double cosine) noexcept {
    constexpr double Start = -0.5;
    return plate == LitPlateNonDirectional
               ? 1.0 / (4.0 * math::Pi<double>)
               : math::Max(cosine - Start, 0.0) / (math::Pi<double> * math::Square(1.0 - Start));
}

Vec3d LitPlateColorOf(uint32 plate) noexcept {
    Vec3d color;
    for (uint32 light = 0; light < 2; ++light) {
        const render::RenderLightDesc desc =
            PathVolumeLitLight(PathTracingSceneContent::VolumeLitPlates, light);
        color = color + desc.color * LitPlateLobe(plate, desc.direction.z);
    }

    return color * (LitPlateColor * LitPlateOpacity);
}

struct LitPlateAnswer {
    Vec3d color;
    // LitPlateGroups이면 견주지 않는다.
    uint32 group = LitPlateGroups;
};

LitPlateAnswer LitPlatePixel(const Vec3d& start, const Vec3d& direction) noexcept {
    const PathTranslucencyBox& floor = LitPlateBoxes[0];
    const double distance = EnterPathBox(floor, start, direction, 0.0).distance;
    const Vec3d position = start + direction * distance;
    LitPlateAnswer answer;
    if (distance <= 0.0 || math::Abs(position.x) > floor.half.x - LitPlateMargin ||
        math::Abs(position.y) > floor.half.y - LitPlateMargin) {
        return answer;
    }

    // 아래에서 비추는 둘째 해는 바닥의 윗면에 닿지 않는다.
    const render::RenderLightDesc sun =
        PathVolumeLitLight(PathTracingSceneContent::VolumeLitPlates, 0);
    uint32 seen = 0;
    double shade = 1.0;
    for (const uint32 plate : {LitPlateNonDirectional, LitPlateDirectional}) {
        const LitPlateCrossing sight = LitPlateCrossingOf(plate, start, direction);
        const LitPlateCrossing shadow = LitPlateCrossingOf(plate, position, sun.direction);
        if (sight == LitPlateCrossing::Unknown || shadow == LitPlateCrossing::Unknown) {
            return answer;
        }

        seen = sight == LitPlateCrossing::Crosses ? plate : seen;
        // 그림자 광선은 판의 두 면을 모두 지난다.
        shade *= shadow == LitPlateCrossing::Crosses ? math::Square(1.0 - LitPlateOpacity) : 1.0;
    }

    const PathReferenceSurface surface{position, Vec3d(0.0, 0.0, 1.0), direction * -1.0};
    answer.color =
        Vec3d::Splat(radia_test::RadiaSceneEmissive) + PathReferenceLight(surface, sun) * shade;
    answer.group = shade < 1.0 ? ShadedFloor : OpenFloor;
    if (seen != 0) {
        answer.color = answer.color * (1.0 - LitPlateOpacity) + LitPlateColorOf(seen);
        answer.group = seen == LitPlateDirectional ? DirectionalPlate : NonDirectionalPlate;
    }

    return answer;
}

// 묶음의 평균을 적고 허용 오차 안인지 돌려준다.
bool ReportLitGroup(const char* name, const RadiaFaceSum& face, double floor,
                    double tolerance) noexcept {
    const Vec3d value = face.AverageValue();
    const Vec3d expected = face.AverageExpected();
    const double error = LargestRelativeError(value, expected, floor);
    printf("        %s: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), error %.4f\n",
           name, face.count, value.x, value.y, value.z, expected.x, expected.y, expected.z, error);
    return error <= tolerance;
}

} // namespace

bool PathSceneHasFogLights(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::FogLights ||
           content == PathTracingSceneContent::FogLightsUnsampled;
}

bool PathSceneHasVolumeLitPlates(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::VolumeLitPlates;
}

Span<const PathTranslucencyBox> PathVolumeLitBoxes() noexcept {
    return LitPlateBoxes;
}

render::RenderLightDesc PathVolumeLitLight(PathTracingSceneContent content, uint32 light) noexcept {
    render::RenderLightDesc desc;
    desc.castShadows = true;
    desc.castVolumetricShadow = true;
    if (PathSceneHasVolumeLitPlates(content)) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = radia_test::RadiaSceneToSun();
        desc.color = Vec3d(6.0, 5.0, 4.0);
        desc.sourceRadius = 0.02f;
        if (light != 0) {
            // 아래에서 비춘다. 바닥에 가리지 않게 그림자를 끈다.
            desc.direction = Vec3d(0.36, -0.48, -0.8);
            desc.color = Vec3d(1.0, 2.0, 3.0);
            desc.castShadows = false;
        }
    } else if (light == 0) {
        desc.kind = render::RenderLightKind::Point;
        desc.position = Vec3d(60.0, -40.0, 140.0);
        desc.color = Vec3d(180000.0, 150000.0, 120000.0);
        desc.attenuationRadius = 500.0;
        desc.sourceRadius = 3.0f;
    } else {
        desc.kind = render::RenderLightKind::Spot;
        desc.position = Vec3d(-40.0, 190.0, 230.0);
        desc.color = Vec3d(200000.0, 280000.0, 360000.0);
        desc.attenuationRadius = 600.0;
        desc.direction = Vec3d(-0.3, 0.2, 1.0).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.sourceRadius = 3.0f;
        desc.cosOuterCone = 0.92f;
        desc.invCosConeDifference = 1.0f / (0.97f - 0.92f);
    }

    desc.tangent = radia_test::RadiaLightTangent(desc.direction);
    return desc;
}

void CheckPathFogLights(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                        PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const bool sampled = content == PathTracingSceneContent::FogLights;
    RadiaFaceSum groups[LitFogGroups];
    double errors[LitFogGroups] = {};
    for (uint32 row = LitFogPixelStep / 2; row < height; row += LitFogPixelStep) {
        for (uint32 column = LitFogPixelStep / 2; column < width; column += LitFogPixelStep) {
            const LitFogAnswer answer =
                LitFogAlong(content, rays, view.cameraLocation, column, row);
            if (answer.group < LitFogGroups) {
                const usize index = static_cast<usize>(row) * width + column;
                const Vec3d value = PixelColor(run.Of(PathTracingSceneImage::Full), index);
                groups[answer.group].Add(value, answer.color);
                errors[answer.group] += LargestRelativeError(value, answer.color, LitFogFloorValue);
            }
        }
    }

    bool enough = true;
    bool right = true;
    bool smooth = true;
    for (uint32 group = 0; group < LitFogGroups; ++group) {
        right = ReportLitGroup(LitFogGroupNames[group], groups[group], LitFogFloorValue,
                               sampled ? LitFogAverageTolerance : LitFogUnsampledTolerance) &&
                right;
        const double error = errors[group] / math::Max(groups[group].count, 1u);
        printf("            average pixel error %.4f\n", error);
        smooth = smooth && error <= LitFogPixelError;
        enough = enough && groups[group].count >= LitFogMinimumPixels;
    }

    check(enough, "scene PA shows the lights in front of the floor and in open fog");
    check(right, "scene PA fog scatters the light of a point light and a spot light");
    if (sampled) {
        check(smooth, "scene PA picking lights along the ray keeps lit fog smooth");
    }
}

void CheckPathVolumeLitPlates(const PathTracingSceneReadback& run,
                              PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view =
        MakePathTracingSceneView(PathTracingSceneContent::VolumeLitPlates, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum groups[LitPlateGroups];
    for (uint32 row = 0; row < height; row += LitPlatePixelStep) {
        for (uint32 column = 0; column < width; column += LitPlatePixelStep) {
            const LitPlateAnswer answer =
                LitPlatePixel(view.cameraLocation, rays.DirectionOf(column, row));
            if (answer.group < LitPlateGroups) {
                const usize index = static_cast<usize>(row) * width + column;
                groups[answer.group].Add(PixelColor(run.Of(PathTracingSceneImage::Full), index),
                                         answer.color);
            }
        }
    }

    bool enough = true;
    bool right = true;
    for (uint32 group = 0; group < LitPlateGroups; ++group) {
        right = ReportLitGroup(LitPlateGroupNames[group], groups[group], LitPlateFloorValue,
                               LitPlateTolerance) &&
                right;
        enough = enough && groups[group].count >= LitPlateMinimumPixels;
    }

    check(enough, "scene PA shows both volume lit plates and their shadows");
    check(right, "scene PA volume lit plates gather light from both sides by their directionality");
}

} // namespace sandbox
