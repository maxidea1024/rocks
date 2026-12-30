#include "MaterialSceneRadiaLighting.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <stdio.h>

#include "MaterialSceneRadiaTerrain.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::DirectIrradiance;
using radia_test::IsClearHit;
using radia_test::LargestError;
using radia_test::LargestRelativeError;
using radia_test::LitConstantColor;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSceneEmissive;
using radia_test::RadiaSceneLight;
using radia_test::RadiaShade;
using radia_test::RadiaSurfaceHit;
using radia_test::ShadeOf;
using radia_test::TraceObjects;
using radia_test::TwoBandIndirectIrradiance;
using render::RadiaVisualization;

constexpr double RadiaLightingMeshShadowMargin = 15.0;
constexpr double RadiaLightingGlobalShadowMargin = 20.0;
// 11·10 bit float와 8 bit 색의 오차를 더한 것이다.
constexpr double RadiaLightingRelativeTolerance = 0.06;
constexpr double RadiaLightingColorTolerance = 0.02;
constexpr double RadiaLightingNormalTolerance = 0.06;
// 틀려도 되는 화소의 비율이다(1 / 값).
constexpr uint32 RadiaLightingWrongShare = 100;

const char* StepName(RadiaVisualization mode) noexcept {
    switch (mode) {
    case RadiaVisualization::Scene:
        return "scene";
    case RadiaVisualization::SurfaceCache:
        return "surface cache";
    case RadiaVisualization::GeometryNormals:
        return "geometry normals";
    case RadiaVisualization::Albedo:
        return "albedo";
    case RadiaVisualization::Normals:
        return "normals";
    case RadiaVisualization::Emissive:
        return "emissive";
    case RadiaVisualization::CardWeights:
        return "card weights";
    case RadiaVisualization::DirectLighting:
        return "direct lighting";
    case RadiaVisualization::DirectLightingUpdates:
        return "direct lighting updates";
    case RadiaVisualization::IndirectLighting:
        return "indirect lighting";
    case RadiaVisualization::IndirectLightingUpdates:
        return "indirect lighting updates";
    case RadiaVisualization::RadiosityFrames:
        return "radiosity frames";
    case RadiaVisualization::None:
    case RadiaVisualization::CardPlacement:
        break;
    }

    return "unknown";
}

constexpr uint32 RadiaLightingWarmupFrames = 10;
// 간접광의 누적(RadiosityTestFrames)이 차고도 남는 수다.
constexpr uint32 RadiosityWarmupFrames = 24;
constexpr uint32 RadiosityTestFrames = 16;

// 직접광만 있을 때 견줄 프레임들이다.
constexpr RadiaLightingSceneStep RadiaLightingSteps[] = {
    {RadiaVisualization::GeometryNormals, false, true},
    {RadiaVisualization::Albedo, false, true},
    {RadiaVisualization::Normals, false, true},
    {RadiaVisualization::DirectLighting, false, true},
    {RadiaVisualization::Scene, false, true},
    {RadiaVisualization::SurfaceCache, false, true},
    {RadiaVisualization::GeometryNormals, true, true},
    {RadiaVisualization::Albedo, true, true},
    {RadiaVisualization::Normals, true, true},
    {RadiaVisualization::DirectLighting, true, true},
    {RadiaVisualization::Scene, true, true},
    {RadiaVisualization::SurfaceCache, true, true},
    {RadiaVisualization::Emissive, true, true},
    {RadiaVisualization::CardWeights, true, true},
    {RadiaVisualization::DirectLightingUpdates, true, true},
    {RadiaVisualization::DirectLighting, true, false},
    {RadiaVisualization::Scene, false, false}};
constexpr uint32 RadiaLightingStepCount =
    static_cast<uint32>(sizeof(RadiaLightingSteps) / sizeof(RadiaLightingSteps[0]));

// 간접광을 더해 견줄 프레임들이다.
constexpr RadiaLightingSceneStep RadiositySteps[] = {
    {RadiaVisualization::IndirectLighting, true, true, true},
    {RadiaVisualization::IndirectLightingUpdates, true, true, true},
    {RadiaVisualization::RadiosityFrames, true, true, true},
    {RadiaVisualization::Scene, true, true, true},
    {RadiaVisualization::IndirectLighting, false, true, true}};
constexpr uint32 RadiosityStepCount =
    static_cast<uint32>(sizeof(RadiositySteps) / sizeof(RadiositySteps[0]));
constexpr uint32 RadiosityFirstFrame =
    RadiaLightingWarmupFrames + RadiaLightingStepCount + RadiosityWarmupFrames;

// 되먹임의 readback(몇 프레임)과 캡처가 끝나고도 남는 수다.
constexpr uint32 FeedbackWarmupFrames = 16;

// 고해상도 페이지를 읽어 견줄 프레임들이다. 값은 거친 페이지일 때와 같아야 한다.
constexpr RadiaLightingSceneStep FeedbackSteps[] = {
    {RadiaVisualization::Albedo, true, true, false, true, true},
    {RadiaVisualization::Normals, true, true, false, true, true},
    {RadiaVisualization::DirectLighting, true, true, false, true, true},
    {RadiaVisualization::SurfaceCache, true, true, false, true, true}};
constexpr uint32 FeedbackStepCount =
    static_cast<uint32>(sizeof(FeedbackSteps) / sizeof(FeedbackSteps[0]));
constexpr uint32 FeedbackFirstFrame =
    RadiosityFirstFrame + RadiosityStepCount + FeedbackWarmupFrames;

// 떠 있는 지형의 거리장과 카드가 준비되고도 남는 수다.
constexpr uint32 CanopyWarmupFrames = 16;

// 떠 있는 지형의 그림자를 견줄 프레임들이다. 카드의 깊이를 따라간 그림자와 전역 거리장의 그림자다.
constexpr RadiaLightingSceneStep CanopySteps[] = {
    {RadiaVisualization::DirectLighting, true, true, false, true, true, true},
    {RadiaVisualization::DirectLighting, true, false, false, true, true, true}};
constexpr uint32 CanopyStepCount =
    static_cast<uint32>(sizeof(CanopySteps) / sizeof(CanopySteps[0]));
constexpr uint32 CanopyFirstFrame = FeedbackFirstFrame + FeedbackStepCount + CanopyWarmupFrames;

// 간접광을 견주는 화소의 간격이다.
constexpr uint32 RadiosityPixelStep = 8;
// probe 사이의 보간, 두 띠 SH, 광선의 치우침 때문에 화소마다는 크게 다를 수 있다. 물체마다의 평균은
// 가깝다.
constexpr double RadiosityAverageTolerance = 0.25;
constexpr double RadiosityPixelTolerance = 0.7;
constexpr uint32 RadiosityWrongShare = 10;

// 화소 하나의 오차가 허용값의 몇 배인가다.
double PixelError(RadiaVisualization mode, const Vec3d& value, const RadiaSurfaceHit& hit,
                  bool lit) noexcept {
    const double cosine =
        lit ? math::Max(Dot(hit.normal, radia_test::RadiaSceneToSun()), 0.0) : 0.0;
    const Vec3d irradiance = radia_test::RadiaSceneSunColor() * cosine;
    const Vec3d albedo = LitConstantColor();
    switch (mode) {
    case RadiaVisualization::GeometryNormals:
    case RadiaVisualization::Normals:
        return LargestError(value, hit.normal * 0.5 + Vec3d::Splat(0.5)) /
               RadiaLightingNormalTolerance;
    case RadiaVisualization::Albedo:
        return LargestError(value, albedo) / RadiaLightingColorTolerance;
    case RadiaVisualization::Emissive:
        return LargestRelativeError(value, Vec3d::Splat(RadiaSceneEmissive), 1.0) /
               (RadiaSceneEmissive * RadiaLightingRelativeTolerance);
    case RadiaVisualization::DirectLighting:
        return LargestRelativeError(value, irradiance, 0.2) / RadiaLightingRelativeTolerance;
    case RadiaVisualization::DirectLightingUpdates:
    case RadiaVisualization::IndirectLightingUpdates:
    case RadiaVisualization::RadiosityFrames:
        // 이번 프레임에 모두 비췄고, 누적이 모두 찼다.
        return LargestError(value, Vec3d::Splat(1.0)) / RadiaLightingColorTolerance;
    case RadiaVisualization::CardWeights:
        // 카드마다의 색은 정하지 않는다. 읽지 못한 곳만 검정이다.
        return value.LengthSquared() > 0.0 ? 0.0 : 2.0;
    default:
        break;
    }

    const Vec3d diffuse(albedo.x * irradiance.x, albedo.y * irradiance.y, albedo.z * irradiance.z);
    const Vec3d expected = diffuse * (1.0 / math::Pi<double>)+Vec3d::Splat(RadiaSceneEmissive);
    return LargestRelativeError(value, expected, 0.05) / RadiaLightingRelativeTolerance;
}

// 간접광이 더해진 그림(IndirectLighting·Scene)을 경로 추적과 견준다. 물체의 면은 셋이 보인다: 바닥,
// 벽의 앞면, 상자의 옆면과 윗면(상자는 하나로 센다).
void CheckRadiosity(const RadiaLightingSceneStep& step, const Array<uint8>& image,
                    RadiaLightingSceneCheck check) noexcept {
    const render::ViewDesc view = MakeRadiaLightingSceneView(step);
    const RadiaCameraRays rays(view, RadiaLightingSceneSize);
    const uint32 width = static_cast<uint32>(RadiaLightingSceneSize.x);
    const uint32 height = static_cast<uint32>(RadiaLightingSceneSize.y);
    const Vec3d albedo = LitConstantColor();
    const RadiaSceneLight light;
    RadiaFaceSum faces[RadiaLightingSceneObjects];
    uint32 count = 0;
    uint32 wrong = 0;
    for (uint32 row = RadiosityPixelStep / 2; row < height; row += RadiosityPixelStep) {
        for (uint32 column = RadiosityPixelStep / 2; column < width; column += RadiosityPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            const uint32 index = row * width + column;
            Vec3d expected = TwoBandIndirectIrradiance(hit, index + 1, light);
            if (step.mode == RadiaVisualization::Scene) {
                const RadiaShade shade = ShadeOf(hit, RadiaLightingMeshShadowMargin);
                if (shade == RadiaShade::Unknown) {
                    continue;
                }

                const Vec3d total = expected + DirectIrradiance(hit, light);
                expected = Vec3d(albedo.x * total.x, albedo.y * total.y, albedo.z * total.z) *
                           (1.0 / math::Pi<double>)+Vec3d::Splat(RadiaSceneEmissive);
            }

            const Vec3d value = PixelColor(image, index);
            faces[hit.object].Add(value, expected);
            ++count;
            wrong += LargestRelativeError(value, expected, 0.1) > RadiosityPixelTolerance ? 1 : 0;
        }
    }

    printf("    scene RL with radiosity %s, %s traces: %u pixels, %u far from the path tracer\n",
           StepName(step.mode), step.meshTraces ? "mesh" : "global", count, wrong);
    check(count > 0 && wrong * RadiosityWrongShare <= count,
          "scene RL the bounced light is close to the path tracer at most pixels");
    for (uint32 object = 0; object < RadiaLightingSceneObjects; ++object) {
        const RadiaFaceSum& face = faces[object];
        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = LargestRelativeError(value, expected, 0.02);
        printf("        %s: %u pixels, (%.3f, %.3f, %.3f), path tracer (%.3f, %.3f, %.3f), error "
               "%.3f\n",
               radia_test::RadiaObjectName(object), face.count, value.x, value.y, value.z,
               expected.x, expected.y, expected.z, error);
        check(face.count > 4 && error <= RadiosityAverageTolerance,
              "scene RL the average bounced light follows the path tracer");
    }
}

} // namespace

uint32 RadiaLightingSceneFrames(radia_test::RadiaRoomFloor floor) noexcept {
    return floor == radia_test::RadiaRoomFloor::Terrain ? CanopyFirstFrame + CanopyStepCount
                                                        : FeedbackFirstFrame + FeedbackStepCount;
}

RadiaLightingSceneStep RadiaLightingSceneStepOf(uint32 frame) noexcept {
    if (frame >= CanopyFirstFrame) {
        return CanopySteps[math::Min(frame - CanopyFirstFrame, CanopyStepCount - 1)];
    }

    if (frame >= FeedbackFirstFrame && frame < FeedbackFirstFrame + FeedbackStepCount) {
        return FeedbackSteps[frame - FeedbackFirstFrame];
    }

    if (frame >= RadiosityFirstFrame && frame < RadiosityFirstFrame + RadiosityStepCount) {
        return RadiositySteps[frame - RadiosityFirstFrame];
    }

    if (frame >= RadiaLightingWarmupFrames &&
        frame < RadiaLightingWarmupFrames + RadiaLightingStepCount) {
        return RadiaLightingSteps[frame - RadiaLightingWarmupFrames];
    }

    RadiaLightingSceneStep step;
    step.compares = false;
    step.canopy = frame >= FeedbackFirstFrame;
    step.feedback = frame >= RadiosityFirstFrame;
    step.meshTraces = step.feedback;
    step.radiosity = frame >= RadiaLightingWarmupFrames && !step.feedback;
    return step;
}

render::ViewDesc MakeRadiaLightingSceneView(const RadiaLightingSceneStep& step) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RadiaLightingSceneSize);
    view.radiaVisualization = step.mode;
    return view;
}

render::RendererSystemSettings
RadiaLightingSceneSettings(const RadiaLightingSceneStep& step) noexcept {
    render::RendererSystemSettings settings;
    settings.distanceFields.global.clipmapExtent = 600.0f;
    settings.distanceFields.global.clipmaps = 2;
    settings.distanceFields.global.staggeredUpdates = false;
    settings.radia.atlasSize = 2048;
    settings.radia.captureFactor = 1.0f;
    settings.radia.refreshFraction = 0.0f;
    settings.radia.texelDensityScale = 1000.0f;
    settings.radia.lighting.updateAll = true;
    settings.radia.lighting.meshDistanceFields = step.meshShadows;
    settings.radia.radiosity.enabled = step.radiosity;
    settings.radia.radiosity.maxFrames = RadiosityTestFrames;
    // 화소마다 적고, 거친 페이지보다 고운 단계를 원하게 한다.
    settings.radia.feedback.enabled = step.feedback;
    settings.radia.feedback.tileSize = 1;
    settings.radia.feedback.levelBias = 2.0f;
    settings.radia.visualize.meshTraceDistance = step.meshTraces ? 100000.0f : 0.0f;
    return settings;
}

void CheckRadiaLightingScene(const RadiaLightingSceneStep& step, const Array<uint8>& image,
                             RadiaLightingSceneCheck check) noexcept {
    const uint32 width = static_cast<uint32>(RadiaLightingSceneSize.x);
    const uint32 height = static_cast<uint32>(RadiaLightingSceneSize.y);
    check(image.Size() == usize{width} * height * 8, "scene RL the image has its size");
    if (image.Size() != usize{width} * height * 8) {
        return;
    }

    if (step.radiosity && (step.mode == RadiaVisualization::IndirectLighting ||
                           step.mode == RadiaVisualization::Scene)) {
        CheckRadiosity(step, image, check);
        return;
    }

    const render::ViewDesc view = MakeRadiaLightingSceneView(step);
    const RadiaCameraRays rays(view, RadiaLightingSceneSize);
    const double shadowMargin =
        step.meshShadows ? RadiaLightingMeshShadowMargin : RadiaLightingGlobalShadowMargin;
    const bool shaded = step.mode == RadiaVisualization::Scene ||
                        step.mode == RadiaVisualization::SurfaceCache ||
                        step.mode == RadiaVisualization::DirectLighting;
    uint32 surface = 0;
    uint32 unread = 0;
    uint32 compared[RadiaLightingSceneObjects] = {};
    uint32 shadowed = 0;
    uint32 canopyShadowed = 0;
    uint32 wrong = 0;
    double worst = 0.0;
    for (uint32 index = 0; index < width * height; ++index) {
        const Vec3d direction = rays.DirectionOf(index % width, index / width);
        const RadiaSurfaceHit hit = TraceObjects(view.cameraLocation, direction);
        if (!hit.found) {
            continue;
        }

        const Vec3d value = PixelColor(image, index);
        ++surface;
        // 카드가 없는 곳은 노랑, 읽지 못한 곳은 분홍이다. 이 장면의 빛은 어느 쪽과도 다르다.
        const bool marked = step.mode == RadiaVisualization::SurfaceCache &&
                            (LargestError(value, Vec3d(1.0, 1.0, 0.0)) < 0.01 ||
                             LargestError(value, Vec3d(1.0, 0.0, 1.0)) < 0.01);
        unread += marked ? 1u : 0u;
        if (!IsClearHit(hit, view.cameraLocation, direction)) {
            continue;
        }

        RadiaShade shade = shaded ? ShadeOf(hit, shadowMargin) : RadiaShade::Lit;
        if (step.canopy) {
            // 화면에서 떠 있는 지형에 가린 화소는 보지 않는다.
            if (CrossesRadiaTerrainCanopy(view.cameraLocation, direction, hit.distance,
                                          shadowMargin)) {
                continue;
            }

            const RadiaShade below = RadiaTerrainCanopyShade(hit.position, shadowMargin);
            canopyShadowed += below == RadiaShade::Shadow ? 1u : 0u;
            shade = shade == RadiaShade::Lit || below == RadiaShade::Shadow ? below : shade;
        }

        if (shade == RadiaShade::Unknown) {
            continue;
        }

        ++compared[hit.object];
        shadowed += shade == RadiaShade::Shadow ? 1u : 0u;
        const double error = PixelError(step.mode, value, hit, shade == RadiaShade::Lit);
        worst = math::Max(worst, error);
        wrong += error <= 1.0 ? 0u : 1u;
    }

    const uint32 total = compared[0] + compared[1] + compared[2];
    printf(
        "    scene RL %s, %s traces, %s shadows%s: %u surface pixels, compared %u floor, %u wall "
        "and %u box (%u in shadow), wrong %u, worst %.2f of the tolerance, unread %u\n",
        StepName(step.mode), step.meshTraces ? "mesh" : "global",
        step.meshShadows ? "mesh" : "global", step.feedback ? ", feedback" : "", surface,
        compared[0], compared[1], compared[2], shadowed, wrong, worst, unread);
    check(compared[0] > 200 && compared[1] > 50 && compared[2] > 20,
          "scene RL compares every object");
    check(!shaded || shadowed > 20, "scene RL sees the shadow of the box");
    if (step.canopy) {
        printf("    scene GT: %u pixels in the shadow of the floating terrain\n", canopyShadowed);
        check(canopyShadowed > 100, "scene GT sees the shadow of the floating terrain");
    }

    check(wrong * RadiaLightingWrongShare <= total,
          "scene RL the traced image follows the material and the light");
    check(unread * RadiaLightingWrongShare <= surface,
          "scene RL the surface cache covers the surfaces");
}

} // namespace sandbox
