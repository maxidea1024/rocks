#include "../Charts/PowerOfTen.h"
#include "TimeNavigation.h"
#include "TimePaint.h"
#include "TimeTickLayout.h"
#include "TrackItemDrag.h"
#include "TrackLaneMetrics.h"

#include <ToolElements/Editing/LabelPool.h>
#include <ToolElements/Editing/ReplaceHandler.h>
#include <ToolElements/Editing/ViewRange.h>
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
// 막대와 행의 위아래 사이, 이름과 막대 끝 사이다.
constexpr float BarInset = 2;
constexpr float BarLabelGap = 6;
// 화면보다 넓은 막대는 이만큼 밖에서 자른다. 둥근 모서리가 보이지 않게 하는 여유다.
constexpr float BarOverscan = 16;
// 아주 짧은 막대도 보이는 폭이다.
constexpr float BarMinimumWidth = 2;
// 키와 이름 사이다.
constexpr float KeyNameGap = 3;
// 줄의 글과 왼쪽 끝 사이다.
constexpr float CaptionInset = 6;
// 이름이 가장 넓을 때 아이콘까지의 폭이다.
constexpr float LongestName = TrackItemIconSize.x + TrackIconGap + TrackNameMaximumWidth;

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

} // namespace

TrackLaneView::TrackLaneView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), laneTops_(allocator),
      markerLanes_(allocator), lanes_(allocator), markerLines_(allocator), ticks_(allocator),
      scratch_(allocator), selection_(allocator), snapTimes_(allocator) {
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
    markerLanes_.Clear();
    lanes_.Clear();
    markerLines_.Clear();
    ClearInsertMark();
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
    markerLanes_.Clear();
    if (auto reserved = laneTops_.TryReserve(count + 1); !reserved) {
        return reserved;
    }

    double top = 0;
    for (usize i = 0; i < count; ++i) {
        (void)laneTops_.TryPushBack(top);
        const TrackLane lane = source_->LaneAt(i);
        top +=
            math::IsFinite(lane.height) && lane.height > 0 ? static_cast<double>(lane.height) : 0;
        if (!lane.hasMarkers || lane.joinsMarkers || lane.sourcePainted) {
            continue;
        }

        if (auto added = markerLanes_.TryPushBack(i); !added) {
            return added;
        }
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
    ReplaceHandler(onScrolled_, Move(handler));
}

usize TrackLaneView::VisibleLaneCount() const noexcept {
    return lanes_.Size();
}

usize TrackLaneView::FirstLaneBelow(double offset) const noexcept {
    usize low = 0;
    usize high = laneTops_.IsEmpty() ? 0 : laneTops_.Size() - 1;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (laneTops_[middle + 1] <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

Result<void> TrackLaneView::ReadShownLanes() noexcept {
    lanes_.Clear();
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    if (source_ == nullptr || !read_ || !pixels.IsValid()) {
        return Result<void>::Success();
    }

    // 화면 끝에 반쯤 걸친 키도 읽는다.
    const double reach = static_cast<double>(icons::CurveKeySize.x) / pixels.PerSecond();
    // 오른쪽에 붙는 이름은 화면 왼쪽 밖의 항목에서도 걸친다.
    const double nameReach = static_cast<double>(LongestName) / pixels.PerSecond();
    const double bottom = scroll_ + static_cast<double>(GetGeometry().size.y);
    Array<TrackItem> items(allocator_);
    for (usize i = FirstLaneBelow(scroll_); i + 1 < laneTops_.Size() && laneTops_[i] < bottom;
         ++i) {
        ShownLane lane(allocator_);
        lane.index = i;
        lane.style = source_->LaneAt(i);
        lane.top = static_cast<float>(laneTops_[i] - scroll_);
        lane.height = static_cast<float>(laneTops_[i + 1] - laneTops_[i]);
        const bool hasNames =
            (lane.style.keyNames || lane.style.hasMarkers) && !lane.style.sourcePainted;
        const bool joins = lane.style.joinsMarkers && !lane.style.sourcePainted;
        items.Clear();
        // 모으는 줄은 앞의 표시가 뒤의 것을 당기므로 화면 밖의 것도 모두 읽는다.
        auto read = source_->ReadItems(
            i,
            joins ? Interval<double>(-ViewRangeLimit, ViewRangeLimit)
                  : Interval<double>(pixels.range.min - reach - (hasNames ? nameReach : 0),
                                     pixels.range.max + reach),
            items);
        if (read && joins) {
            read = JoinMarkers(items);
        }

        for (TrackItem& item : items) {
            // 이름 때문에 더 읽은 범위의 막대는 보이지 않는다.
            if (item.kind == TrackItemKind::Bar && item.end < pixels.range.min - reach) {
                continue;
            }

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

Result<void> TrackLaneView::ReadMarkerLines() noexcept {
    markerLines_.Clear();
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    if (source_ == nullptr || !read_ || !pixels.IsValid()) {
        return Result<void>::Success();
    }

    const double bottom = scroll_ + static_cast<double>(GetGeometry().size.y);
    Array<TrackItem> items(allocator_);
    for (const usize lane : markerLanes_) {
        if (laneTops_[lane] >= bottom) {
            break;
        }

        items.Clear();
        if (auto read = source_->ReadItems(lane, pixels.range, items); !read) {
            return read;
        }

        const float top = static_cast<float>(math::Max(laneTops_[lane] - scroll_, 0.0));
        for (const TrackItem& item : items) {
            if (item.kind != TrackItemKind::Marker) {
                continue;
            }

            if (auto added = markerLines_.TryPushBack({item.id, item.start, item.color, top});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Box2<float> TrackLaneView::BoxOf(const ShownLane& lane, const ShownItem& shown) const noexcept {
    const TrackItem& item = shown.item;
    const Vec2 size = GetGeometry().size;
    const TimePixels pixels(*scale_, size.x);
    const uint8 tiers = math::Max(lane.style.tiers, uint8{1});
    const float tierHeight = (lane.height - LaneSeparator) / static_cast<float>(tiers);
    const float top =
        lane.top +
        tierHeight * static_cast<float>(math::Min(item.tier, static_cast<uint8>(tiers - 1)));
    if (item.kind == TrackItemKind::Key) {
        const Vec2 half = icons::CurveKeySize * 0.5f;
        const Vec2 center{pixels.X(item.start), top + tierHeight * 0.5f};
        return {center - half, center + half};
    }

    const float low = top + BarInset;
    const float high = top + math::Max(tierHeight - BarInset, BarInset);
    if (item.kind == TrackItemKind::Marker) {
        const float width = MarkerLabelGap * 2 + ContentWidth(shown);
        const float x = pixels.X(item.start);
        // 오른쪽 끝에서 잘리면 왼쪽에 놓는다. 왼쪽에서도 잘리면 이름의 앞이 보이게 그대로 둔다.
        const bool goesLeft = x <= size.x && x + width > size.x && x - width >= 0;
        const float left = goesLeft ? x - width : x;
        return {{left, low}, {left + width, high}};
    }

    const float left = math::Max(pixels.X(item.start), -BarOverscan);
    const float right = math::Min(pixels.X(item.end), size.x + BarOverscan);
    return {{left, low}, {math::Max(right, left + BarMinimumWidth), high}};
}

Box2<float> TrackLaneView::KeyNameBoxOf(const ShownLane& lane,
                                        const ShownItem& shown) const noexcept {
    const Box2<float> key = BoxOf(lane, shown);
    const float left = key.max.x + KeyNameGap;
    return {{left, key.min.y}, {left + ContentWidth(shown), key.max.y}};
}

float TrackLaneView::ContentWidth(const ShownItem& shown) noexcept {
    return shown.nameWidth + (shown.showsIcon ? TrackItemIconSize.x : 0) +
           (shown.showsIcon && shown.nameWidth > 0 ? TrackIconGap : 0);
}

float TrackLaneView::ContentLeft(const ShownLane& lane, const ShownItem& shown) const noexcept {
    const Box2<float> box = BoxOf(lane, shown);
    switch (shown.item.kind) {
    case TrackItemKind::Key:
        return box.max.x + KeyNameGap;
    case TrackItemKind::Marker:
        return box.min.x + MarkerLabelGap;
    case TrackItemKind::Bar:
        break;
    }

    // 왼쪽이 화면 밖인 막대도 이름은 보이는 자리에서 시작한다.
    return math::Max(box.min.x, 0.0f) + BarLabelGap;
}

Box2<float> TrackLaneView::IconBoxOf(const ShownLane& lane, const ShownItem& shown) const noexcept {
    const Box2<float> box = BoxOf(lane, shown);
    const Vec2 at{ContentLeft(lane, shown), (box.min.y + box.max.y - TrackItemIconSize.y) * 0.5f};
    return {at, at + TrackItemIconSize};
}

Result<void> TrackLaneView::AddName(ShownItem& shown, Vec2 at, Vec2 extent,
                                    ColorRef color) noexcept {
    float x = at.x;
    float width = extent.x;
    // 단으로 나눈 낮은 막대에는 들어가지 않을 수 있다. 키의 이름은 상자가 없다.
    const bool fits = width >= TrackItemIconSize.x &&
                      (shown.item.kind == TrackItemKind::Key || extent.y >= TrackItemIconSize.y);
    if (!shown.item.icon.IsNull() && fits) {
        shown.showsIcon = true;
        x += TrackItemIconSize.x + TrackIconGap;
        width -= TrackItemIconSize.x + TrackIconGap;
    }

    // 막대의 이름은 막대의 끝에서만 잘린다.
    if (shown.item.kind != TrackItemKind::Bar) {
        width = math::Min(width, TrackNameMaximumWidth);
    }

    // 글자 한 자도 못 넣을 자리다.
    if (width < fontSize_) {
        return Result<void>::Success();
    }

    scratch_.Clear();
    if (auto named = ResolveDisplayText(shown.item.name, scratch_);
        !named && named.Error() == ErrorCode::OutOfMemory) {
        return named;
    }

    if (scratch_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto added =
            labels_->Add(*shaper_, scratch_.View(), fontSize_, color, {x, at.y}, {0, 0.5f});
        !added) {
        return added;
    }

    const usize label = labels_->Count() - 1;
    shown.label = static_cast<int32>(label);
    shown.nameWidth = math::Min(labels_->SizeAt(label).x, width);
    return Result<void>::Success();
}

Result<void> TrackLaneView::AddKeyNames(ShownLane& lane) noexcept {
    // 다음 항목은 왼쪽 끝으로 정한다. 같은 자리면 뒤에 그리는 것이 다음이다. 막대의 상자는 화면
    // 밖에서 잘리므로 처음 시간으로 본다.
    struct Edge {
        float x;
        usize item;
    };
    Array<Edge> edges(allocator_);
    if (auto reserved = edges.TryReserve(lane.items.Size()); !reserved) {
        return reserved;
    }

    const TimePixels pixels(*scale_, GetGeometry().size.x);
    for (usize i = 0; i < lane.items.Size(); ++i) {
        const ShownItem& shown = lane.items[i];
        const float left = shown.item.kind == TrackItemKind::Bar ? pixels.X(shown.item.start)
                                                                 : BoxOf(lane, shown).min.x;
        (void)edges.TryPushBack({left, i});
    }

    edges.Sort([](const Edge& left, const Edge& right) noexcept {
        return left.x < right.x || (left.x == right.x && left.item < right.item);
    });
    for (usize i = 0; i < edges.Size(); ++i) {
        ShownItem& shown = lane.items[edges[i].item];
        if (shown.item.kind != TrackItemKind::Key) {
            continue;
        }

        const Box2<float> box = BoxOf(lane, shown);
        const float x = box.max.x + KeyNameGap;
        const float width = i + 1 < edges.Size()
                                ? math::Min(edges[i + 1].x - KeyNameGap - x, LongestName)
                                : LongestName;
        if (auto added =
                AddName(shown, {x, (box.min.y + box.max.y) * 0.5f}, {width, box.max.y - box.min.y},
                        ColorRef::FromTheme(ThemeSlot::Foreground));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TrackLaneView::AddCaption(ShownLane& lane) noexcept {
    const Text caption = source_->LaneCaption(lane.index);
    if (caption.IsEmpty()) {
        return Result<void>::Success();
    }

    scratch_.Clear();
    if (auto resolved = ResolveDisplayText(caption, scratch_);
        !resolved && resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    if (scratch_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = labels_->Add(
        *shaper_, scratch_.View(), fontSize_, ColorRef::FromTheme(ThemeSlot::Foreground),
        {CaptionInset, lane.top + (lane.height - LaneSeparator) * 0.5f}, {0, 0.5f});
    if (added) {
        lane.caption = static_cast<int32>(labels_->Count() - 1);
    }

    return added;
}

Result<void> TrackLaneView::BuildLabels() noexcept {
    const ColorRef inBox = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    labels_->Begin();
    for (ShownLane& lane : lanes_) {
        if (auto added = AddCaption(lane); !added) {
            return added;
        }

        // 소스가 그리는 줄이다.
        if (lane.style.sourcePainted) {
            continue;
        }

        for (ShownItem& shown : lane.items) {
            const Box2<float> box = BoxOf(lane, shown);
            const float middle = (box.min.y + box.max.y) * 0.5f;
            const float height = box.max.y - box.min.y;
            Result<void> added = Result<void>::Success();
            if (shown.item.kind == TrackItemKind::Bar) {
                const float x = ContentLeft(lane, shown);
                added = AddName(shown, {x, middle}, {box.max.x - BarLabelGap - x, height}, inBox);
            } else if (shown.item.kind == TrackItemKind::Marker) {
                added = AddName(shown, {0, middle}, {LongestName, height}, inBox);
                // 상자의 폭은 이름을 재야 알고, 자리는 폭에 달려 있다.
                if (added && shown.label >= 0) {
                    const float x = ContentLeft(lane, shown) +
                                    (shown.showsIcon ? TrackItemIconSize.x + TrackIconGap : 0);
                    labels_->MoveTo(static_cast<usize>(shown.label), {x, middle}, {0, 0.5f});
                }
            }

            if (!added) {
                return added;
            }
        }

        if (lane.style.keyNames) {
            if (auto added = AddKeyNames(lane); !added) {
                return added;
            }
        }
    }

    labels_->End();
    return Result<void>::Success();
}

Result<void> TrackLaneView::Rebuild() noexcept {
    if (auto read = ReadShownLanes(); !read) {
        return read;
    }

    if (auto read = ReadMarkerLines(); !read) {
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
    if (hovered_.part == TrackItemPart::Icon && !item.iconToolTip.IsEmpty()) {
        text = item.iconToolTip.Clone();
    } else if (!item.toolTip.IsEmpty()) {
        text = item.toolTip.Clone();
    } else if (item.kind == TrackItemKind::Bar) {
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
