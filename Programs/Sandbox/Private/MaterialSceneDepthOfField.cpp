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

const DepthOfFieldSceneBox SceneBoxes[DepthOfFieldSceneBoxCount] = {
    {"focus", Vec3d(FocusDistance, 0.0, 0.0), 50.0, false, false},
    {"near", Vec3d(68.0, -45.0, 0.0), 12.0, false, true},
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
    view.post.antiAliasing = kind == DepthOfFieldSceneView::DeferredTemporal
                                 ? render::AntiAliasingMethod::TemporalAA
                                 : render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.depthOfField =
        kind != DepthOfFieldSceneView::DeferredOff && kind != DepthOfFieldSceneView::ForwardOff;
    if (kind != DepthOfFieldSceneView::DeferredDefaultLens) {
        view.post.cameraFstop = SceneFstop;
        view.post.depthOfField.focalDistance = static_cast<float>(FocusDistance);
        view.depthOfFieldSettings.maxForegroundRadius = SceneMaxRadius;
        view.depthOfFieldSettings.maxBackgroundRadius = SceneMaxRadius;
    }

    return view;
}

void CheckDepthOfFieldScene(const DepthOfFieldSceneCapture (&captures)[DepthOfFieldSceneViewCount],
                            uint32 samples, DepthOfFieldSceneCheck check) noexcept {
    const usize bytes = static_cast<usize>(DepthOfFieldSceneSize.x) *
                        static_cast<usize>(DepthOfFieldSceneSize.y) * 4 * sizeof(uint16);
    bool ready = true;
    for (const DepthOfFieldSceneCapture& capture : captures) {
        ready &= capture.view != nullptr && capture.color != nullptr &&
                 capture.color->Size() == bytes && capture.view->preExposure > 0.0f;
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
}

} // namespace sandbox
