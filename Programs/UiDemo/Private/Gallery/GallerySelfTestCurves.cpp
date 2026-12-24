#include "GallerySelfTestCurves.h"

#include "GallerySelfTestInput.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurvePreview.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogGalleryCurves{"UiDemo.SelfTest"};
// Size 곡선의 둘째 키다(CurveSampleData).
constexpr double SizeKeyTime = 1;
constexpr double SizeKeyValue = 1;
constexpr Vec2 KeyDrag{0, 40};
constexpr usize ScaleDistribution = 2;
// 첫 막대(0–3.5초)를 잡는 시간과 옮기는 길이다. 막대 끝의 자르기 손잡이를 피한다.
constexpr double BarGrabTime = 1.5;
constexpr double BarMove = 1;
constexpr TrackItemId FirstBar{1};
constexpr double TimeTolerance = 1.0e-6;

bool Failed(StringView step) noexcept {
    Log::Error(LogGalleryCurves, "Curve gallery self-test failed: {Step}", step);
    return false;
}

bool PressEscape(Application& app) noexcept {
    return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) &&
           app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape));
}

} // namespace

bool VerifyGalleryCurves(Application& app, DockManager& area, const CurvesPage& page,
                         const Geometry& viewport) noexcept {
    if (!page.data || !page.curves || !page.stacked || !page.gradient ||
        !area.ActivateTab(GalleryWindow::CurvesTab) || !app.UpdatePaintCache(viewport, 1) ||
        !Reveal(app, *page.curves, viewport)) {
        return Failed("the Curves tab could not be shown");
    }

    // 키를 끌면 소스가 바뀌고 같은 소스를 보는 다른 화면도 다시 그린다.
    CurveView& curves = *page.curves;
    const Vec2 key =
        curves.GetGeometry().render.Apply(curves.Space().ToPixel(SizeKeyTime, SizeKeyValue));
    const uint64 stackedSamples = page.stacked->SampleCount();
    if (!curves.HitTest(key).IsKey() || !app.RoutePointer({PointerEventType::Down, key}) ||
        !app.RoutePointer({PointerEventType::Move, key + KeyDrag}) || !curves.IsDraggingKeys()) {
        return Failed("the key could not be dragged");
    }

    page.stacked->Refresh();
    if (!app.UpdatePaintCache(viewport, 1) ||
        !(page.data->size.Evaluate(SizeKeyTime) < SizeKeyValue) ||
        page.stacked->SampleCount() == stackedSamples) {
        return Failed("the dragged key did not change both views");
    }

    if (!PressEscape(app) || !app.RoutePointer({PointerEventType::Up, key + KeyDrag}) ||
        page.data->size.Evaluate(SizeKeyTime) != SizeKeyValue) {
        return Failed("Escape did not restore the key");
    }

    // 분포 칸의 곡선 미리보기를 누르면 그 곡선이 맨 위 화면에 더해진다(그대로 둔다).
    DistributionValueBox* box = page.distributions[ScaleDistribution].Get();
    const CurvePreview* preview = box ? box->Preview(0) : nullptr;
    const usize count = curves.CurveCount();
    if (!preview || !Reveal(app, *preview, viewport)) {
        return Failed("the distribution has no curve preview");
    }

    const Optional<Vec2> at = Center(preview);
    if (!at || !app.RoutePointer({PointerEventType::Down, *at}) ||
        !app.RoutePointer({PointerEventType::Up, *at}) || curves.CurveCount() != count + 1) {
        return Failed("the preview did not open its curve");
    }

    // 정지점은 양 끝을 포함해 색 넷, 불투명도 넷이다.
    return (page.gradient->Stops(GradientStopKind::Color).Size() == 4 &&
            page.gradient->Stops(GradientStopKind::Opacity).Size() == 4) ||
           Failed("the gradient stops are wrong");
}

bool VerifyGalleryTimeline(Application& app, DockManager& area, const TimelinePage& page,
                           const Geometry& viewport) noexcept {
    if (!page.data || !page.scale || !page.ruler || !page.lanes || !page.curves ||
        !area.ActivateTab(GalleryWindow::TimelineTab) || !app.UpdatePaintCache(viewport, 1) ||
        !Reveal(app, *page.lanes, viewport)) {
        return Failed("the Timeline tab could not be shown");
    }

    // 눈금 줄에서 확대하면 곡선 화면도 같은 시간을 본다.
    const Interval<double> before = page.scale->Range();
    page.scale->Zoom(before.min, 0.5);
    const Interval<double>& shown = page.curves->Space().Time();
    if (!app.UpdatePaintCache(viewport, 1) ||
        math::Abs(shown.max - page.scale->Range().max) > TimeTolerance ||
        !(shown.max < before.max) || !page.scale->SetRange(before) ||
        !app.UpdatePaintCache(viewport, 1)) {
        return Failed("the curves do not follow the time scale");
    }

    const Geometry& geometry = page.lanes->GetGeometry();
    const double perSecond = static_cast<double>(geometry.size.x) / before.Size();
    const Vec2 from =
        geometry.render.Apply({static_cast<float>((BarGrabTime - before.min) * perSecond),
                               TimelineSampleTracks::LaneHeight * 0.5f});
    const Vec2 to = from + Vec2{static_cast<float>(BarMove * perSecond), 0};
    TrackItem bar;
    if (page.lanes->HitTest(from).id != FirstBar ||
        !app.RoutePointer({PointerEventType::Down, from}) ||
        !app.RoutePointer({PointerEventType::Move, to}) || !page.lanes->IsDragging() ||
        !page.data->tracks.FindItem(FirstBar, bar) ||
        math::Abs(bar.start - BarMove) > page.scale->Format().ShortestStep()) {
        return Failed("the bar was not dragged");
    }

    if (!PressEscape(app) || !app.RoutePointer({PointerEventType::Up, to}) ||
        !page.data->tracks.FindItem(FirstBar, bar) || bar.start != 0) {
        return Failed("Escape did not restore the bar");
    }

    page.lanes->ClearSelection();
    return static_cast<bool>(app.UpdatePaintCache(viewport, 1)) ||
           Failed("the Timeline tab could not be drawn");
}

} // namespace rocks::ui::gallery
