#include "MaterialSceneDepthOfField.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double FocusDistance = 250.0;
constexpr float SceneFstop = 0.05f;
constexpr float SceneMaxRadius = 0.05f;

// 가까운 불투명 상자는 옆면(깊이 68–84)까지 43열 왼쪽에 있다. 가까운 반투명 상자를 읽는
// 자리(62–66열)가 번짐 반경(폭의 5% = 9.6픽셀, 5각 조리개 꼭짓점은 11픽셀) 밖이어야 뒤 배경이 검은
// 하늘 그대로다.
const DepthOfFieldSceneBox SceneBoxes[DepthOfFieldSceneBoxCount] = {
    {"focus", Vec3d(FocusDistance, 0.0, 0.0), 50.0, false, false},
    {"near", Vec3d(68.0, -54.0, 0.0), 8.0, false, true},
    {"far", Vec3d(1300.0, 520.0, 0.0), 130.0, false, true},
    {"near translucent", Vec3d(68.0, -22.4, 0.0), 6.1, true, false},
    {"far translucent", Vec3d(1300.0, 950.0, 0.0), 130.0, true, true}};

// 상자 위 가장자리에서 이만큼(픽셀) 안쪽·바깥쪽 자리를 읽는다. jitter(±0.5)와 MSAA 가장자리 픽셀에
// 걸리지 않는 가장 가까운 자리다.
constexpr double EdgeOffset = 1.5;
// 가로로 이만큼의 픽셀을 평균한다(표본 잡음).
constexpr int32 AveragedColumns = 5;
// 그대로인 가장자리와 번진 가장자리의 판정이다(DOF를 끈 상자 색에 대한 비율).
constexpr double SharpTolerance = 0.03;
constexpr double BlurredChange = 0.05;

struct Edge {
    double inside = 0.0;
    double outside = 0.0;
};

// 노출 배율을 나눈 RGB 합이다.
double SumAt(const DepthOfFieldSceneCapture& capture, int32 x, int32 y) noexcept {
    const usize pixel =
        static_cast<usize>(y) * static_cast<usize>(DepthOfFieldSceneSize.x) + static_cast<usize>(x);
    uint16 halves[4] = {};
    memcpy(halves, capture.color->Data() + pixel * sizeof(halves), sizeof(halves));
    double sum = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        sum += double{platform::PlatformMath::HalfToFloat(halves[channel])};
    }

    return sum / double{capture.view->preExposure};
}

// world 점의 픽셀 자리다(jitter 없는 투영 — 카메라는 원점에서 +X를 보고 가로 화각이 90도다).
Vec2d PixelOf(const Vec3d& world) noexcept {
    const double half = DepthOfFieldSceneSize.x * 0.5;
    return Vec2d(half + world.y / world.x * half,
                 DepthOfFieldSceneSize.y * 0.5 - world.z / world.x * half);
}

double AverageAt(const DepthOfFieldSceneCapture& capture, double x, double y) noexcept {
    const int32 column = static_cast<int32>(math::Floor(x));
    const int32 row = static_cast<int32>(math::Floor(y));
    double sum = 0.0;
    for (int32 index = 0; index < AveragedColumns; ++index) {
        sum += SumAt(capture, column + index - AveragedColumns / 2, row);
    }

    return sum / AveragedColumns;
}

Edge MeasureEdge(const DepthOfFieldSceneCapture& capture,
                 const DepthOfFieldSceneBox& box) noexcept {
    const Vec2d top = PixelOf(box.front + Vec3d(0.0, 0.0, box.half));
    return Edge{AverageAt(capture, top.x, top.y + EdgeOffset),
                AverageAt(capture, top.x, top.y - EdgeOffset)};
}

// DOF를 끈 view를 기준으로 상자마다 가장자리를 본다.
void CheckEdges(const char* name, const DepthOfFieldSceneCapture& off,
                const DepthOfFieldSceneCapture& on, uint32 samples,
                DepthOfFieldSceneCheck check) noexcept {
    for (const DepthOfFieldSceneBox& box : SceneBoxes) {
        const Vec2d center = PixelOf(box.front);
        const double level = AverageAt(off, center.x, center.y);
        const Edge reference = MeasureEdge(off, box);
        const Edge drawn = MeasureEdge(on, box);
        char what[160];
        snprintf(what, sizeof(what), "scene DF %s (%u samples) shows a sharp %s box without DOF",
                 name, samples, box.name);
        const bool visible = level > 0.05 && math::Abs(reference.inside - level) <= 0.01 * level &&
                             math::Abs(reference.outside) <= 0.01 * level;
        check(visible, what);
        if (!visible) {
            printf("    scene DF %s %s box without DOF: level %.5f inside %.5f outside %.5f\n",
                   name, box.name, level, reference.inside, reference.outside);
            continue;
        }

        const double inside = drawn.inside / level;
        const double outside = drawn.outside / level;
        printf("    scene DF %s (%u samples) %s box: inside %.4f outside %.4f of its color\n", name,
               samples, box.name, inside, outside);
        const bool sharp =
            math::Abs(inside - 1.0) <= SharpTolerance && math::Abs(outside) <= SharpTolerance;
        const bool blurred = inside < 1.0 - BlurredChange && inside > outside &&
                             outside > BlurredChange && outside < 1.0;
        snprintf(what, sizeof(what), "scene DF %s (%u samples) %s the edge of the %s box", name,
                 samples, box.blurred ? "blurs" : "keeps", box.name);
        check(box.blurred ? blurred : sharp, what);
    }
}

// 상자마다 가운데의 가시화 색이다: 초점 앞은 초록, 초점은 검정, 뒤는 파랑이다. 반투명 상자는 깊이를
// 쓰지 않아 뒤의 하늘(가장 먼 파랑)이 보인다. 장면 휘도는 0.1까지만 섞인다.
constexpr double VisualizeColorScale = 0.8 * 0.9;
constexpr double VisualizeSceneShare = 0.1;
constexpr double VisualizeTolerance = 0.02;

void CheckVisualize(const DepthOfFieldSceneCapture& capture,
                    DepthOfFieldSceneCheck check) noexcept {
    const double nearTransition = capture.view->post.depthOfField.nearTransitionRegion;
    const double farTransition = capture.view->post.depthOfField.farTransitionRegion;
    for (const DepthOfFieldSceneBox& box : SceneBoxes) {
        const Vec2d center = PixelOf(box.front);
        const usize pixel = static_cast<usize>(math::Floor(center.y)) *
                                static_cast<usize>(DepthOfFieldSceneSize.x) +
                            static_cast<usize>(math::Floor(center.x));
        const uint8* got = capture.color->Data() + pixel * 4;
        const double depth = box.translucent ? 1.0e20 : box.front.x;
        const double green = math::Clamp((FocusDistance - depth) / nearTransition, 0.0, 1.0);
        const double blue = math::Clamp((depth - FocusDistance) / farTransition, 0.0, 1.0);
        const double expected[3] = {0.0, green * VisualizeColorScale, blue * VisualizeColorScale};
        bool matches = true;
        for (uint32 channel = 0; channel < 3; ++channel) {
            const double value = got[channel] / 255.0;
            matches &= value >= expected[channel] - VisualizeTolerance &&
                       value <= expected[channel] + VisualizeSceneShare + VisualizeTolerance;
        }

        printf("    scene DF visualization %s box: %d %d %d\n", box.name, got[0], got[1], got[2]);
        char what[128];
        snprintf(what, sizeof(what), "scene DF visualization colors the %s box by its depth",
                 box.name);
        check(matches, what);
    }
}

} // namespace

Span<const DepthOfFieldSceneBox> DepthOfFieldSceneBoxes() noexcept {
    return Span<const DepthOfFieldSceneBox>(SceneBoxes, DepthOfFieldSceneBoxCount);
}

render::ViewDesc MakeDepthOfFieldSceneView(DepthOfFieldSceneView kind) noexcept {
    const bool forward =
        kind == DepthOfFieldSceneView::ForwardOff || kind == DepthOfFieldSceneView::Forward;
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{static_cast<uint32>(kind), 1}};
    view.renderSize = DepthOfFieldSceneSize;
    view.bufferSize = DepthOfFieldSceneSize;
    view.renderPath = forward ? render::RenderPath::ForwardPlus : render::RenderPath::Deferred;
    const bool visualize = kind == DepthOfFieldSceneView::DeferredVisualize;
    view.post.antiAliasing = kind == DepthOfFieldSceneView::DeferredTemporal || visualize
                                 ? render::AntiAliasingMethod::TemporalAA
                                 : render::AntiAliasingMethod::None;
    view.realtimeUpdate = render::IsTemporalAntiAliasing(view.post.antiAliasing);
    view.motionBlur = false;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.depthOfField =
        kind != DepthOfFieldSceneView::DeferredOff && kind != DepthOfFieldSceneView::ForwardOff;
    if (kind != DepthOfFieldSceneView::DeferredDefaultLens) {
        view.post.cameraFstop = SceneFstop;
        view.post.depthOfField.focalDistance = static_cast<float>(FocusDistance);
        view.depthOfFieldSettings.maxForegroundRadius = SceneMaxRadius;
        view.depthOfFieldSettings.maxBackgroundRadius = SceneMaxRadius;
    }

    if (visualize) {
        view.visualizeDepthOfField = true;
        view.renderSize = IntVec2(DepthOfFieldSceneSize.x / 2, DepthOfFieldSceneSize.y / 2);
        view.bufferSize = view.renderSize;
        view.outputSize = DepthOfFieldSceneSize;
    }

    return view;
}

void CheckDepthOfFieldScene(const DepthOfFieldSceneCapture (&captures)[DepthOfFieldSceneViewCount],
                            uint32 samples, DepthOfFieldSceneCheck check) noexcept {
    const usize bytes = DepthOfFieldSceneImageBytes(DepthOfFieldSceneView::Deferred);
    bool ready = true;
    for (uint32 index = 0; index < DepthOfFieldSceneViewCount; ++index) {
        const DepthOfFieldSceneCapture& capture = captures[index];
        ready &= capture.view != nullptr && capture.color != nullptr &&
                 capture.color->Size() ==
                     DepthOfFieldSceneImageBytes(static_cast<DepthOfFieldSceneView>(index)) &&
                 capture.view->preExposure > 0.0f;
    }

    check(ready, "scene DF views read back");
    if (!ready) {
        return;
    }

    const auto at =
        [&captures](DepthOfFieldSceneView kind) noexcept -> const DepthOfFieldSceneCapture& {
        return captures[static_cast<uint32>(kind)];
    };
    const DepthOfFieldSceneCapture& off = at(DepthOfFieldSceneView::DeferredOff);
    const DepthOfFieldSceneCapture& plain = at(DepthOfFieldSceneView::DeferredDefaultLens);
    check(memcmp(off.color->Data(), plain.color->Data(), bytes) == 0,
          "scene DF the default lens draws the same bytes as a view without DOF");
    CheckEdges("Deferred", off, at(DepthOfFieldSceneView::Deferred), samples, check);
    CheckEdges("Deferred temporal", off, at(DepthOfFieldSceneView::DeferredTemporal), samples,
               check);
    CheckEdges("Forward+", at(DepthOfFieldSceneView::ForwardOff),
               at(DepthOfFieldSceneView::Forward), samples, check);
    CheckVisualize(at(DepthOfFieldSceneView::DeferredVisualize), check);
}

} // namespace sandbox
