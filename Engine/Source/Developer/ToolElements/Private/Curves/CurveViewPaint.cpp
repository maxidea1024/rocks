#include "../Charts/PowerOfTen.h"
#include "../Time/TimePaint.h"
#include "BufferedCurve.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <ToolElements/Editing/EditPaint.h>
#include <ToolElements/Editing/LabelPool.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Time/TimeScale.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurvePaint{"ToolElements.Curves"};
// 격자 선의 불투명도다(글자색에 곱한다).
constexpr float CurveMinorGridAlpha = 0.05f;
constexpr float CurveMajorGridAlpha = 0.10f;
constexpr float CurveZeroGridAlpha = 0.30f;
// 칸의 바탕 불투명도와 칸을 나누는 가로선 수다(UE).
constexpr float CurveLaneAlpha = 0.04f;
// 곡선 두께와 가리킨 곡선에 더하는 두께다(UE).
constexpr float CurveThickness = 2.0f;
// 보관한 곡선의 색과 굵기다(UE BufferedCurveColor).
constexpr LinearColor CurveBufferedColor{0.4f, 0.4f, 0.4f, 1.0f};
constexpr float CurveBufferedThickness = 1.0f;
constexpr float CurveHoverThickness = 1.5f;
// 첫 키 앞과 마지막 키 뒤의 점선이다.
constexpr float CurveOutsideDash = 4.0f;
// 키 그림을 곡선 선과 떼어 보이는 바탕 테두리다.
constexpr float CurveKeyBorder = 1.0f;
// 키와 접선 손잡이를 잇는 선이다.
constexpr float CurveHandleLineAlpha = 0.6f;
constexpr float CurveHandleLineThickness = 1.0f;
// 값 점선의 불투명도와 점 길이다.
constexpr float CurveGuideAlpha = 0.6f;
constexpr float CurveGuideDash = 6.0f;
// 선택 상자의 채움과 테두리 불투명도다.
constexpr float CurveMarqueeFillAlpha = 0.15f;
constexpr float CurveMarqueeEdgeAlpha = 0.8f;
// 툴팁의 시간 자릿수를 정하는 간격(픽셀)이다.
constexpr double CurveToolTipPixels = 1.0;

constexpr TextLiteral CurveToolTipText =
    Loc("ToolElements.CurveView.ToolTip", "{Name}\nTime: {Time}\nValue: {Value}",
        {.note = "Tooltip of the curve or key under the cursor; Name is the curve name."});

VectorImageKey KeyIcon(CurveInterp interp) noexcept {
    switch (interp) {
    case CurveInterp::Constant:
        return icons::CurveKeyConstant;
    case CurveInterp::Linear:
        return icons::CurveKeyLinear;
    case CurveInterp::Cubic:
        break;
    }

    return icons::CurveKeyCubic;
}

} // namespace

Result<void> CurveView::PaintLanes(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor ink = list.Theme().Get(ThemeSlot::Foreground);
    for (const auto& track : tracks_) {
        const Box2<float> lane = LaneOf(*track);
        auto painted = PaintSolid(list, geometry, lane, WithAlpha(ink, CurveLaneAlpha), layer);
        for (int32 i = 0; painted && i <= CurveLaneDivisions; ++i) {
            const float at = static_cast<float>(i) / static_cast<float>(CurveLaneDivisions);
            const float y = math::Round(lane.min.y + (lane.max.y - lane.min.y) * at);
            // 위·가운데·아래가 굵은 선이다.
            painted = PaintSolid(
                list, geometry, {{lane.min.x, y}, {lane.max.x, y + 1}},
                WithAlpha(ink, i % 2 == 0 ? CurveMajorGridAlpha : CurveMinorGridAlpha), layer);
        }

        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveView::PaintGrid(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Vec2 size = geometry.size;
    const LinearColor ink = list.Theme().Get(ThemeSlot::Foreground);
    const auto alpha = [](double value, bool major) noexcept {
        return value == 0 ? CurveZeroGridAlpha : major ? CurveMajorGridAlpha : CurveMinorGridAlpha;
    };
    for (const CurveGridLine& line : valueLines_) {
        const auto y = static_cast<float>(math::Round(space_.ValueToPixel(line.value)));
        if (auto painted = PaintSolid(list, geometry, {{0, y}, {size.x, y + 1}},
                                      WithAlpha(ink, alpha(line.value, line.major)), layer);
            !painted) {
            return painted;
        }
    }

    for (const TimeTick& tick : timeTicks_) {
        const auto x = static_cast<float>(math::Round(space_.TimeToPixel(tick.time)));
        if (auto painted = PaintSolid(list, geometry, {{x, 0}, {x + 1, size.y}},
                                      WithAlpha(ink, alpha(tick.time, tick.major)), layer);
            !painted) {
            return painted;
        }
    }

    return labels_->Paint(list, layer);
}

Result<void> CurveView::PaintGuide(PaintList& list, int32 layer) const noexcept {
    if (!valueGuide_) {
        return Result<void>::Success();
    }

    const Geometry& geometry = GetGeometry();
    LineStyle style;
    style.color = WithAlpha(list.Theme().Get(ThemeSlot::Foreground), CurveGuideAlpha);
    style.thickness = 1;
    style.dashLength = CurveGuideDash;
    style.antialias = false;
    const auto paint = [&](const CurveSpace& space, const Box2<float>& area) noexcept {
        const auto y = static_cast<float>(space.ValueToPixel(*valueGuide_));
        if (!(y >= area.min.y && y <= area.max.y)) {
            return Result<void>::Success();
        }

        const Vec2 line[] = {{area.min.x, y}, {area.max.x, y}};
        return list.TryAddLines(geometry, line, style, layer);
    };
    const Box2<float> whole{{0, 0}, geometry.size};
    if (mode_ == CurveViewMode::Absolute) {
        return paint(space_, whole);
    }

    for (const auto& track : tracks_) {
        if (auto painted =
                paint(SpaceOf(*track), mode_ == CurveViewMode::Stacked ? LaneOf(*track) : whole);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveView::PaintBuffered(PaintList& list, int32 layer) const noexcept {
    LineStyle style;
    style.color = CurveBufferedColor;
    style.thickness = CurveBufferedThickness;
    for (const auto& entry : buffered_) {
        const BufferedCurve& buffered = *entry;
        const Track* track = FindTrack(buffered.shownWith);
        if (track == nullptr || buffered.points.IsEmpty() || !IsSelectionTarget(*track)) {
            continue;
        }

        if (auto painted = list.TryAddLines(GetGeometry(), buffered.points.View(), style, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveView::PaintTrack(PaintList& list, const Track& track, bool hovered,
                                   int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Span<const Vec2> points = track.points.View();
    LineStyle style;
    style.color = track.source->Color();
    style.thickness = CurveThickness + (hovered ? CurveHoverThickness : 0.0f);
    if (track.keys.IsEmpty()) {
        style.dashLength = CurveOutsideDash;
        return list.TryAddLines(geometry, points, style, layer);
    }

    // 점은 x가 줄지 않는다. 첫 키와 마지막 키의 x로 셋으로 나눈다(경계 점은 양쪽이 함께 쓴다).
    const CurveSpace space = SpaceOf(track);
    // 점과 같은 float로 재야 키 자신의 점이 키 밖으로 밀리지 않는다.
    const float firstKey = space.ToPixel(track.keys[0].time, 0).x;
    const float lastKey = space.ToPixel(track.keys[track.keys.Size() - 1].time, 0).x;
    usize first = 0;
    while (first < points.Size() && points[first].x < firstKey) {
        ++first;
    }

    usize last = first;
    while (last < points.Size() && points[last].x <= lastKey) {
        ++last;
    }

    const auto paint = [&](usize begin, usize end, bool outside) noexcept {
        if (end <= begin + 1) {
            return Result<void>::Success();
        }

        style.dashLength = outside ? CurveOutsideDash : 0.0f;
        return list.TryAddLines(geometry, points.Slice(begin, end - begin), style, layer);
    };
    auto painted = paint(0, math::Min(first + 1, points.Size()), true);
    if (painted) {
        painted = paint(first, last, false);
    }

    return painted ? paint(last == 0 ? 0 : last - 1, points.Size(), true) : Move(painted);
}

Result<void> CurveView::PaintKeys(PaintList& list, const Track& track, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const CurveSpace space = SpaceOf(track);
    const Vec2 size = icons::CurveKeySize;
    const Vec2 border{CurveKeyBorder, CurveKeyBorder};
    const LinearColor backing = list.Theme().Get(ThemeSlot::Recessed);
    const LinearColor selectedInk = list.Theme().Get(ThemeSlot::ForegroundHover);
    const auto icon = [&](Vec2 center, Vec2 extent, VectorImageKey image,
                          LinearColor color) noexcept {
        const Vec2 at = center - extent * 0.5f;
        return list.TryAddBrush(geometry.MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                                Brush::Vector(image, extent), color, layer);
    };
    const double reach = size.x / space.PixelsPerTime();
    bool drew = false;
    bool drewSelected = false;
    Vec2 previous{};
    for (usize i = track.FirstKeyFrom(space.Time().min - reach);
         i < track.keys.Size() && track.keys[i].time <= space.Time().max + reach; ++i) {
        const CurveKeyView& key = track.keys[i];
        const Vec2 at = space.ToPixel(key.time, key.value);
        if (at.y < -size.y || at.y > geometry.size.y + size.y) {
            continue;
        }

        const bool selected = selection_.Contains({track.id, key.handle});
        // 같은 픽셀에 몰린 키는 하나만 그린다. 고른 키는 가려지지 않게 한다.
        if (drew && math::Abs(at.x - previous.x) < 1 && math::Abs(at.y - previous.y) < 1 &&
            (drewSelected || !selected)) {
            continue;
        }

        drew = true;
        drewSelected = selected;
        previous = at;
        const VectorImageKey image = KeyIcon(key.shape.interp);
        const bool hovered = hovered_.curve == track.id && hovered_.key == key.handle &&
                             hovered_.part == CurveKeyPart::Key;
        const Vec2 extent = hovered ? size + border * 2 : size;
        auto painted = icon(at, extent + border * 2, image, backing);
        if (painted) {
            painted = icon(at, extent, image, selected ? selectedInk : track.source->Color());
        }

        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveView::PaintHandles(PaintList& list, const Track& track,
                                     int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor selectedInk = list.Theme().Get(ThemeSlot::ForegroundHover);
    const LinearColor color = track.source->Color();
    Result<void> painted = Result<void>::Success();
    ForEachHandle(track, [&](const CurveKeyView& key, CurveKeyPart part, Vec2 from,
                             Vec2 to) noexcept {
        if (!painted) {
            return;
        }

        const Vec2 line[] = {from, to};
        painted = list.TryAddLines(geometry, line,
                                   {.color = WithAlpha(color, CurveHandleLineAlpha),
                                    .thickness = CurveHandleLineThickness},
                                   layer);
        if (!painted) {
            return;
        }

        const bool hovered = hovered_ == CurveHit{track.id, key.handle, part};
        const Vec2 extent = hovered
                                ? icons::CurveHandleSize + Vec2{CurveKeyBorder, CurveKeyBorder} * 2
                                : icons::CurveHandleSize;
        const Vec2 at = to - extent * 0.5f;
        painted = list.TryAddBrush(
            geometry.MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}),
            Brush::Vector(icons::CurveTangentHandle, extent),
            selection_.Contains({track.id, key.handle, part}) ? selectedInk : color, layer);
    });
    return painted;
}

Result<void> CurveView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    auto painted = PaintSolid(list, geometry, {{0, 0}, geometry.size},
                              list.Theme().Get(ThemeSlot::Recessed), layer);
    if (!painted || !space_.IsValid()) {
        return painted;
    }

    if (mode_ == CurveViewMode::Stacked) {
        painted = PaintLanes(list, layer);
    }

    if (painted) {
        painted = PaintGrid(list, layer);
    }

    if (painted) {
        painted = PaintGuide(list, layer);
    }

    if (painted && bufferedVisible_) {
        painted = PaintBuffered(list, layer);
    }

    for (usize i = 0; painted && i < tracks_.Size(); ++i) {
        painted = PaintTrack(list, *tracks_[i], tracks_[i]->id == hovered_.curve, layer);
    }

    for (usize i = 0; painted && i < tracks_.Size(); ++i) {
        painted = PaintHandles(list, *tracks_[i], layer);
    }

    for (usize i = 0; painted && i < tracks_.Size(); ++i) {
        painted = PaintKeys(list, *tracks_[i], layer);
    }

    if (painted && timeScale_) {
        painted = PaintOutsidePlayRange(list, geometry, *timeScale_, layer);
    }

    if (painted && keyTimeLimit_) {
        painted =
            PaintOutside(list, geometry, static_cast<float>(space_.TimeToPixel(keyTimeLimit_->min)),
                         static_cast<float>(space_.TimeToPixel(keyTimeLimit_->max)), layer);
    }

    if (!painted || gesture_ != Gesture::Marquee) {
        return painted;
    }

    const LinearColor primary = list.Theme().Get(ThemeSlot::Primary);
    const Vec2 low{math::Min(pressAt_.x, dragAt_.x), math::Min(pressAt_.y, dragAt_.y)};
    const Vec2 high{math::Max(pressAt_.x, dragAt_.x), math::Max(pressAt_.y, dragAt_.y)};
    painted =
        PaintSolid(list, geometry, {low, high}, WithAlpha(primary, CurveMarqueeFillAlpha), layer);
    const Vec2 outline[] = {low, {high.x, low.y}, high, {low.x, high.y}, low};
    return painted ? list.TryAddLines(geometry, outline,
                                      {.color = WithAlpha(primary, CurveMarqueeEdgeAlpha),
                                       .thickness = 1,
                                       .antialias = false},
                                      layer)
                   : Move(painted);
}

Result<Text> CurveView::HoverText() const noexcept {
    using Made = Result<Text>;
    const Track* track = FindTrack(hovered_.curve);
    if (track == nullptr || gesture_ != Gesture::None || !space_.IsValid()) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const CurveSpace space = SpaceOf(*track);
    double time = space.TimeAt(static_cast<double>(hoverAt_.x));
    double value = track->source->Evaluate(time);
    if (const CurveKeyView* key = FindKey({hovered_.curve, hovered_.key})) {
        time = key->time;
        value = key->value;
    }

    if (hoverText_.IsBound()) {
        return hoverText_.Execute(*track->source, time, value);
    }

    // 한 픽셀이 구별되는 만큼의 자릿수다.
    String timeText(allocator_);
    String valueText(allocator_);
    auto written =
        FormatTime(timeScale_ ? timeScale_->Format() : timeFormat_, time,
                   PowerOfTenAtMost(CurveToolTipPixels / space.PixelsPerTime()), timeText);
    if (written) {
        written =
            FormatChartValue(value, CurveToolTipPixels / space.PixelsPerValue(), false, valueText);
    }

    if (!written) {
        return Made::Failure(written.Error());
    }

    return Made::Success(CurveToolTipText.Format({{"Name", track->source->Name()},
                                                  {"Time", Text::FromValue(timeText.View())},
                                                  {"Value", Text::FromValue(valueText.View())}}));
}

void CurveView::UpdateHoverToolTip() noexcept {
    const SharedPtr<TextLabel> label = hoverLabel_.Lock();
    if (!label) {
        return;
    }

    auto text = HoverText();
    if (auto bound = text ? BindPlainLabel(*label, shaper_, text.Value(), fontSize_)
                          : Result<void>::Failure(text.Error());
        !bound) {
        Log::Warning(LogCurvePaint, "The curve tooltip could not be updated: {Error}",
                     ErrorCodeName(bound.Error()));
    }
}

Result<SharedPtr<Element>> CurveView::MakeHoverToolTip() noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto text = HoverText();
    if (!text) {
        return Made::Failure(text.Error());
    }

    auto label = MakePlainLabel(allocator_, shaper_, text.Value(), fontSize_);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Made::Failure(!label ? label.Error() : tip.Error());
    }

    if (auto built = tip.Value()->Construct({.text = label.Value()}); !built) {
        return Made::Failure(built.Error());
    }

    hoverLabel_ = WeakPtr<TextLabel>(label.Value());
    return Made::Success(tip.Value());
}

} // namespace rocks::ui
