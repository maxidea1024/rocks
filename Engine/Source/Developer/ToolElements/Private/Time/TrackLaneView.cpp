#include "../Charts/PowerOfTen.h"
#include "../Editing/LabelPool.h"
#include "TimeNavigation.h"
#include "TimePaint.h"
#include "TimeTickLayout.h"
#include "TrackItemDrag.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTracks{"ToolElements.Time"};
// 행 바탕과 세로선의 불투명도다(글자색에 곱한다).
constexpr float LaneFillAlpha = 0.04f;
constexpr float LaneGridAlpha = 0.10f;
// 행 사이를 비우는 픽셀이다.
constexpr float LaneSeparator = 1;
// 막대와 행의 위아래 사이, 모서리 반경, 이름과 막대 끝 사이다.
constexpr float BarInset = 2;
constexpr float BarRadius = 3;
constexpr float BarLabelGap = 6;
constexpr float BarOutline = 1;
constexpr float BarSelectedOutline = 2;
constexpr float BarFillAlpha = 0.75f;
// 화면보다 넓은 막대는 이만큼 밖에서 자른다. 둥근 모서리가 보이지 않게 하는 여유다.
constexpr float BarOverscan = 16;
// 아주 짧은 막대도 보이는 폭이다.
constexpr float BarMinimumWidth = 2;
constexpr float ReadOnlyAlpha = 0.5f;
constexpr float KeyBorder = 1;
constexpr float MarqueeFillAlpha = 0.15f;
constexpr float MarqueeEdgeAlpha = 0.8f;

constexpr TextLiteral TrackSummaryText =
    Loc("ToolElements.TrackLanes.Summary",
        "{Lanes, plural, one {# track} other {# tracks}}, "
        "{Items, plural, one {# item selected} other {# items selected}}",
        {.note = "Screen reader summary of the timeline track area."});
constexpr TextLiteral TrackKeyToolTipText =
    Loc("ToolElements.TrackLanes.KeyToolTip", "Time: {Time}",
        {.note = "Tooltip of a timeline key without a name."});
constexpr TextLiteral TrackNamedKeyToolTipText =
    Loc("ToolElements.TrackLanes.NamedKeyToolTip", "{Name}\nTime: {Time}",
        {.note = "Tooltip of a timeline key."});
constexpr TextLiteral TrackBarToolTipText =
    Loc("ToolElements.TrackLanes.BarToolTip", "{Name}\n{Start} \xE2\x80\x93 {End}",
        {.note = "Tooltip of a timeline bar: its name, start time and end time."});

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

TrackLaneView::TrackLaneView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), laneTops_(allocator),
      lanes_(allocator), ticks_(allocator), scratch_(allocator), selection_(allocator) {
    SetClipToBounds(true);
}

TrackLaneView::~TrackLaneView() noexcept {
    if (scale_) {
        scale_->RemoveOnChanged(handle_);
    }
}

Result<void> TrackLaneView::Initialize(const Args& args) noexcept {
    if (scale_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.scale || !shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto labels = UniquePtr<LabelPool>::TryMake(allocator_, allocator_);
    auto navigation = UniquePtr<TimeNavigation>::TryMake(allocator_);
    auto drag = UniquePtr<TrackItemDrag>::TryMake(allocator_, allocator_);
    auto probe = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!labels || !navigation || !drag || !probe) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto tip = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !tip) {
        return tip;
    }

    auto added = args.scale->AddOnChanged(
        TimeScale::ChangedHandler::CreateRaw(this, &TrackLaneView::OnScaleChanged));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    labels_ = Move(labels.Value());
    navigation_ = Move(navigation.Value());
    drag_ = Move(drag.Value());
    probe_ = probe.Value();
    scale_ = args.scale;
    handle_ = added.Value();
    source_ = args.source;
    listener_ = args.listener;
    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    return Result<void>::Success();
}

void TrackLaneView::SetSource(TrackLaneSource* source) noexcept {
    if (source == source_) {
        return;
    }

    CancelGesture();
    SetHovered({});
    source_ = source;
    read_ = false;
    scroll_ = 0;
    laneTops_.Clear();
    lanes_.Clear();
    ClearSelection();
    ViewChanged();
}

void TrackLaneView::ViewChanged() noexcept {
    dirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

void TrackLaneView::OnScaleChanged(TimeScaleChange change) noexcept {
    if (change == TimeScaleChange::Range || change == TimeScaleChange::Format) {
        ViewChanged();
    } else if (change == TimeScaleChange::PlayRange) {
        InvalidatePaint();
    }
}

void TrackLaneView::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    ViewChanged();
}

void TrackLaneView::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Sync(); }));
    if (!timer) {
        Log::Warning(LogTracks, "The track view cannot follow outside changes: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = timer.Value();
}

void TrackLaneView::Refresh() noexcept {
    Sync();
}

void TrackLaneView::Sync() noexcept {
    if (source_ == nullptr || (read_ && source_->Revision() == revision_)) {
        return;
    }

    const uint64 revision = source_->Revision();
    if (auto read = ReadLaneTops(); !read) {
        // 다음 확인 때 다시 읽는다.
        read_ = false;
        Log::Warning(LogTracks, "The tracks could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    revision_ = revision;
    read_ = true;
    scroll_ = math::Min(scroll_, MaxScrollOffset());
    TrackItem item;
    auto dropped = selection_.EraseIf(
        [&](TrackItemId id) noexcept -> bool { return !source_->FindItem(id, item).IsOk(); });
    ViewChanged();
    if (!dropped || dropped.Value() > 0) {
        SelectionChanged();
    }
}

Result<void> TrackLaneView::ReadLaneTops() noexcept {
    const usize count = source_->LaneCount();
    laneTops_.Clear();
    if (auto reserved = laneTops_.TryReserve(count + 1); !reserved) {
        return reserved;
    }

    double top = 0;
    for (usize i = 0; i < count; ++i) {
        (void)laneTops_.TryPushBack(top);
        const float height = source_->LaneAt(i).height;
        top += math::IsFinite(height) && height > 0 ? static_cast<double>(height) : 0;
    }

    (void)laneTops_.TryPushBack(top);
    return Result<void>::Success();
}

void TrackLaneView::SetScrollOffset(double offset) noexcept {
    const double next =
        math::IsFinite(offset) ? math::Clamp(offset, 0.0, MaxScrollOffset()) : scroll_;
    if (next != scroll_) {
        scroll_ = next;
        ViewChanged();
    }
}

double TrackLaneView::ScrollOffset() const noexcept {
    return scroll_;
}

double TrackLaneView::MaxScrollOffset() const noexcept {
    const double total = laneTops_.IsEmpty() ? 0 : laneTops_[laneTops_.Size() - 1];
    return math::Max(total - static_cast<double>(GetGeometry().size.y), 0.0);
}

void TrackLaneView::SetOnScrolled(ChangedHandler&& handler) noexcept {
    onScrolled_ = Move(handler);
}

usize TrackLaneView::VisibleLaneCount() const noexcept {
    return lanes_.Size();
}

Result<void> TrackLaneView::ReadShownLanes() noexcept {
    lanes_.Clear();
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    if (source_ == nullptr || !read_ || !pixels.IsValid()) {
        return Result<void>::Success();
    }

    // 화면 끝에 반쯤 걸친 키도 읽는다.
    const double reach = static_cast<double>(icons::CurveKeySize.x) / pixels.PerSecond();
    const Interval<double> time(pixels.range.min - reach, pixels.range.max + reach);
    const double bottom = scroll_ + static_cast<double>(GetGeometry().size.y);
    usize low = 0;
    usize high = laneTops_.Size() - 1;
    // 아래 끝이 화면 위보다 아래인 첫 행이다.
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (laneTops_[middle + 1] <= scroll_) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    Array<TrackItem> items(allocator_);
    for (usize i = low; i + 1 < laneTops_.Size() && laneTops_[i] < bottom; ++i) {
        ShownLane lane(allocator_);
        lane.readOnly = source_->LaneAt(i).readOnly;
        lane.top = static_cast<float>(laneTops_[i] - scroll_);
        lane.height = static_cast<float>(laneTops_[i + 1] - laneTops_[i]);
        items.Clear();
        auto read = source_->ReadItems(i, time, items);
        for (TrackItem& item : items) {
            if (read) {
                read = lane.items.TryPushBack({Move(item)});
            }
        }

        if (read) {
            read = lanes_.TryPushBack(Move(lane));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Box2<float> TrackLaneView::BoxOf(const ShownLane& lane, const TrackItem& item) const noexcept {
    const Vec2 size = GetGeometry().size;
    const TimePixels pixels(*scale_, size.x);
    if (item.kind == TrackItemKind::Key) {
        const Vec2 half = icons::CurveKeySize * 0.5f;
        const Vec2 center{pixels.X(item.start), lane.top + (lane.height - LaneSeparator) * 0.5f};
        return {center - half, center + half};
    }

    const float left = math::Max(pixels.X(item.start), -BarOverscan);
    const float right = math::Min(pixels.X(item.end), size.x + BarOverscan);
    return {{left, lane.top + BarInset},
            {math::Max(right, left + BarMinimumWidth),
             lane.top + math::Max(lane.height - LaneSeparator - BarInset, BarInset)}};
}

Result<void> TrackLaneView::BuildLabels() noexcept {
    labels_->Begin();
    for (ShownLane& lane : lanes_) {
        for (ShownItem& shown : lane.items) {
            shown.label = -1;
            if (shown.item.kind != TrackItemKind::Bar) {
                continue;
            }

            const Box2<float> box = BoxOf(lane, shown.item);
            // 글자 한 자도 못 넣을 막대다.
            if (box.max.x - box.min.x < BarLabelGap * 2 + fontSize_) {
                continue;
            }

            scratch_.Clear();
            if (auto named = ResolveDisplayText(shown.item.name, scratch_);
                !named && named.Error() == ErrorCode::OutOfMemory) {
                return named;
            }

            if (scratch_.IsEmpty()) {
                continue;
            }

            // 왼쪽이 화면 밖인 막대도 이름은 보이는 자리에서 시작한다.
            const float x = math::Max(box.min.x, 0.0f) + BarLabelGap;
            if (auto added = labels_->Add(*shaper_, scratch_.View(), fontSize_,
                                          ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                                          {x, (box.min.y + box.max.y) * 0.5f}, {0, 0.5f});
                !added) {
                return added;
            }

            shown.label = static_cast<int32>(labels_->Count() - 1);
        }
    }

    labels_->End();
    return Result<void>::Success();
}

Result<void> TrackLaneView::Rebuild() noexcept {
    if (auto read = ReadShownLanes(); !read) {
        return read;
    }

    auto step = MeasureTimeTickStep(scale_->Format(), scale_->Range(),
                                    static_cast<double>(GetGeometry().size.x), *shaper_, fontSize_,
                                    *probe_, scratch_);
    auto built = step ? BuildTimeTicks(scale_->Range(), step.Value(), ticks_)
                      : Result<void>::Failure(step.Error());
    return built ? BuildLabels() : Move(built);
}

Vec2 TrackLaneView::ComputeDesiredSize(float) const noexcept {
    return TrackLaneViewDefaultSize;
}

Result<void> TrackLaneView::Arrange(const Geometry& geometry) noexcept {
    dirty_ = dirty_ || !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!scale_) {
        return Result<void>::Success();
    }

    StartPolling();
    Sync();
    scroll_ = math::Min(scroll_, MaxScrollOffset());
    if (dirty_) {
        dirty_ = false;
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogTracks, "The track view could not be rebuilt: {Error}",
                         ErrorCodeName(rebuilt.Error()));
        }
    }

    return labels_->Arrange(geometry);
}

Result<void> TrackLaneView::PaintBar(PaintList& list, const ShownLane& lane, const ShownItem& shown,
                                     int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const TrackItem& item = shown.item;
    const Box2<float> box = BoxOf(lane, item);
    const Geometry bar =
        geometry.MakeChild(box.max - box.min, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {});
    const bool selected = selection_.Contains(item.id);
    const float alpha = item.readOnly || lane.readOnly ? ReadOnlyAlpha : 1.0f;
    LinearColor outline = item.color;
    if (selected || hovered_.id == item.id) {
        outline = list.Theme().Get(selected ? ThemeSlot::ForegroundHover : ThemeSlot::Foreground);
    }

    auto painted =
        list.TryAddBrush(bar,
                         Brush::RoundedBox(WithAlpha(item.color, BarFillAlpha * alpha), BarRadius,
                                           WithAlpha(outline, selected ? 1.0f : alpha),
                                           selected ? BarSelectedOutline : BarOutline),
                         {1, 1, 1, 1}, layer);
    if (!painted || shown.label < 0) {
        return painted;
    }

    // 이름은 막대 안에서 자른다.
    const float width = box.max.x - box.min.x - BarLabelGap;
    const Geometry inner = geometry.MakeChild({math::Max(width, 0.0f), box.max.y - box.min.y},
                                              {1, 0, 0, 1, box.min.x, box.min.y}, {}, {});
    if (auto clipped = list.PushClip(inner); !clipped) {
        return clipped;
    }

    painted = labels_->PaintOne(list, static_cast<usize>(shown.label), layer);
    list.PopClip();
    return painted;
}

Result<void> TrackLaneView::PaintKeys(PaintList& list, const ShownLane& lane,
                                      int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor backing = list.Theme().Get(ThemeSlot::Recessed);
    const LinearColor selectedInk = list.Theme().Get(ThemeSlot::ForegroundHover);
    const auto icon = [&](Vec2 center, Vec2 extent, VectorImageKey image,
                          LinearColor color) noexcept {
        const Vec2 at = center - extent * 0.5f;
        return list.TryAddBrush(geometry.MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                                Brush::Vector(image, extent), color, layer);
    };
    const Vec2 border{KeyBorder, KeyBorder};
    bool drew = false;
    bool drewSelected = false;
    float previous = 0;
    for (const ShownItem& shown : lane.items) {
        const TrackItem& item = shown.item;
        if (item.kind != TrackItemKind::Key) {
            continue;
        }

        const Box2<float> box = BoxOf(lane, item);
        const bool selected = selection_.Contains(item.id);
        // 같은 픽셀에 몰린 키는 하나만 그린다. 고른 키는 가려지지 않게 한다.
        if (drew && math::Abs(box.min.x - previous) < 1 && (drewSelected || !selected)) {
            continue;
        }

        drew = true;
        drewSelected = selected;
        previous = box.min.x;
        const Vec2 center = (box.min + box.max) * 0.5f;
        const Vec2 extent =
            hovered_.id == item.id ? icons::CurveKeySize + border * 2 : icons::CurveKeySize;
        const VectorImageKey image = KeyIcon(item.interp);
        const float alpha = item.readOnly || lane.readOnly ? ReadOnlyAlpha : 1.0f;
        auto painted = icon(center, extent + border * 2, image, backing);
        if (painted) {
            painted =
                icon(center, extent, image, selected ? selectedInk : WithAlpha(item.color, alpha));
        }

        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> TrackLaneView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Vec2 size = geometry.size;
    const ThemeColors& theme = list.Theme();
    auto painted =
        PaintSolid(list, geometry, {{0, 0}, size}, theme.Get(ThemeSlot::Recessed), layer);
    if (!painted || !scale_ || size.x <= 0) {
        return painted;
    }

    const LinearColor ink = theme.Get(ThemeSlot::Foreground);
    for (usize i = 0; painted && i < lanes_.Size(); ++i) {
        const ShownLane& lane = lanes_[i];
        const float bottom = lane.top + lane.height - LaneSeparator;
        if (bottom > lane.top) {
            painted = PaintSolid(list, geometry, {{0, lane.top}, {size.x, bottom}},
                                 WithAlpha(ink, LaneFillAlpha), layer);
        }
    }

    const TimePixels pixels(*scale_, size.x);
    for (usize i = 0; painted && i < ticks_.Size(); ++i) {
        if (ticks_[i].major) {
            const float x = math::Round(pixels.X(ticks_[i].time));
            painted = PaintSolid(list, geometry, {{x, 0}, {x + 1, size.y}},
                                 WithAlpha(ink, LaneGridAlpha), layer);
        }
    }

    for (usize i = 0; painted && i < lanes_.Size(); ++i) {
        for (const ShownItem& shown : lanes_[i].items) {
            if (painted && shown.item.kind == TrackItemKind::Bar) {
                painted = PaintBar(list, lanes_[i], shown, layer);
            }
        }

        if (painted) {
            painted = PaintKeys(list, lanes_[i], layer);
        }
    }

    if (painted) {
        painted = PaintOutsidePlayRange(list, geometry, *scale_, layer);
    }

    if (!painted || gesture_ != Gesture::Marquee) {
        return painted;
    }

    const LinearColor primary = theme.Get(ThemeSlot::Primary);
    const Vec2 low{math::Min(pressAt_.x, dragAt_.x), math::Min(pressAt_.y, dragAt_.y)};
    const Vec2 high{math::Max(pressAt_.x, dragAt_.x), math::Max(pressAt_.y, dragAt_.y)};
    painted = PaintSolid(list, geometry, {low, high}, WithAlpha(primary, MarqueeFillAlpha), layer);
    const Vec2 outline[] = {low, {high.x, low.y}, high, {low.x, high.y}, low};
    return painted ? list.TryAddLines(geometry, outline,
                                      {.color = WithAlpha(primary, MarqueeEdgeAlpha),
                                       .thickness = 1,
                                       .antialias = false},
                                      layer)
                   : Move(painted);
}

Result<SharedPtr<Element>> TrackLaneView::MakeHoverToolTip() noexcept {
    using Made = Result<SharedPtr<Element>>;
    const ShownItem* shown = FindShown(hovered_.id);
    if (shown == nullptr || gesture_ != Gesture::None) {
        return Made::Failure(ErrorCode::NotFound);
    }

    // 한 픽셀이 구별되는 만큼의 자릿수다.
    const TrackItem& item = shown->item;
    const double precision =
        PowerOfTenAtMost(1 / TimePixels(*scale_, GetGeometry().size.x).PerSecond());
    String start(allocator_);
    String end(allocator_);
    String name(allocator_);
    auto written = FormatTime(scale_->Format(), item.start, precision, start);
    if (written) {
        written = FormatTime(scale_->Format(), item.end, precision, end);
    }

    if (!written) {
        return Made::Failure(written.Error());
    }

    (void)ResolveDisplayText(item.name, name);
    Text text;
    if (item.kind == TrackItemKind::Bar) {
        text = TrackBarToolTipText.Format({{"Name", item.name},
                                           {"Start", Text::FromValue(start.View())},
                                           {"End", Text::FromValue(end.View())}});
    } else if (name.IsEmpty()) {
        text = TrackKeyToolTipText.Format({{"Time", Text::FromValue(start.View())}});
    } else {
        text = TrackNamedKeyToolTipText.Format(
            {{"Name", item.name}, {"Time", Text::FromValue(start.View())}});
    }

    auto label = MakePlainLabel(allocator_, shaper_, text, fontSize_);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Made::Failure(!label ? label.Error() : tip.Error());
    }

    if (auto built = tip.Value()->Construct({.text = label.Value()}); !built) {
        return Made::Failure(built.Error());
    }

    return Made::Success(tip.Value());
}

AccessibleRole TrackLaneView::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Text TrackLaneView::DefaultAccessibleText() const noexcept {
    const usize lanes = laneTops_.IsEmpty() ? 0 : laneTops_.Size() - 1;
    return TrackSummaryText.Format({{"Lanes", lanes}, {"Items", selection_.Count()}});
}

} // namespace rocks::ui
