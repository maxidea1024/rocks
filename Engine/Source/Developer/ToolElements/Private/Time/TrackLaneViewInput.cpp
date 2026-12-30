#include "TimeNavigation.h"
#include "TimePixels.h"
#include "TrackItemDrag.h"
#include "TrackLaneMetrics.h"
#include "TrackSnap.h"

#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Editing/ReplaceHandler.h>
#include <ToolElements/Editing/LabelPool.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

#include <Base/InitializerList.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTrackInput{"ToolElements.Time"};
// 키 그림 밖으로 이만큼까지 잡힌다.
constexpr float KeyHitMargin = 2;
// 붙었다고 보는 거리(픽셀)다.
constexpr double SnappedTolerance = 0.5;
// 막대 끝 손잡이는 막대 폭의 이 비율을 넘지 않는다.
constexpr float GripFraction = 0.25f;
// 프레임이 없을 때 한 칸 옮기기가 보이는 폭에서 차지하는 비율이다.
constexpr double NudgeFraction = 0.01;
constexpr uint8 DoubleClickCount = 2;

constexpr bool IsBarEnd(TrackItemPart part) noexcept {
    return part == TrackItemPart::Start || part == TrackItemPart::End;
}

constexpr TextLiteral MoveItemsText =
    Loc("ToolElements.TrackLanes.MoveItems", "Move Items", {.note = "Undo entry of a timeline."});
constexpr TextLiteral TrimItemsText =
    Loc("ToolElements.TrackLanes.TrimItems", "Trim Items",
        {.note = "Undo entry of a timeline: dragging the end of a bar."});
constexpr TextLiteral DeleteItemsText = Loc("ToolElements.TrackLanes.DeleteItems", "Delete Items",
                                            {.note = "Undo entry of a timeline."});
constexpr TextLiteral NudgeItemsText =
    Loc("ToolElements.TrackLanes.NudgeItems", "Nudge Items",
        {.note = "Undo entry of a timeline: moving by one frame with the keyboard."});

} // namespace

void TrackLaneView::BeginEdit(const Text& label) noexcept {
    editing_ = true;
    if (listener_ != nullptr) {
        listener_->BeginEdit(label);
    }
}

void TrackLaneView::EndEdit(bool applied) noexcept {
    if (!editing_) {
        return;
    }

    editing_ = false;
    if (listener_ != nullptr) {
        listener_->EndEdit(applied);
    }
}

usize TrackLaneView::SelectedCount() const noexcept {
    return selection_.Count();
}

bool TrackLaneView::IsSelected(TrackItemId id) const noexcept {
    return selection_.Contains(id);
}

void TrackLaneView::SetOnSelectionChanged(ChangedHandler&& handler) noexcept {
    ReplaceHandler(onSelectionChanged_, Move(handler));
}

void TrackLaneView::SetOnRightClick(ClickHandler&& handler) noexcept {
    ReplaceHandler(onRightClick_, Move(handler));
}

void TrackLaneView::SetOnDoubleClick(ClickHandler&& handler) noexcept {
    ReplaceHandler(onDoubleClick_, Move(handler));
}

void TrackLaneView::SetOnClick(ClickHandler&& handler) noexcept {
    ReplaceHandler(onClick_, Move(handler));
}

void TrackLaneView::SetOnDragged(DragHandler&& handler) noexcept {
    ReplaceHandler(onDragged_, Move(handler));
}

void TrackLaneView::SetInsertMark(usize lane, double time) noexcept {
    if (!math::IsFinite(time) ||
        (insertMark_ && insertMark_->lane == lane && insertMark_->time == time)) {
        return;
    }

    insertMark_ = InsertMark{lane, time};
    InvalidatePaint();
}

void TrackLaneView::ClearInsertMark() noexcept {
    if (insertMark_) {
        insertMark_.Reset();
        InvalidatePaint();
    }
}

const Optional<double>& TrackLaneView::SnapLine() const noexcept {
    return snapLine_;
}

void TrackLaneView::SelectionChanged() noexcept {
    InvalidatePaint();
    onSelectionChanged_.ExecuteIfBound();
}

Result<void> TrackLaneView::Select(TrackItemId id, SelectMode mode) noexcept {
    TrackItem item;
    if (source_ == nullptr || id == TrackItemId::None) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto found = source_->FindItem(id, item); !found) {
        return Result<void>::Failure(found.Error());
    }

    if (mode == SelectMode::Remove || (mode == SelectMode::Toggle && selection_.Contains(id))) {
        (void)selection_.Erase(id);
        SelectionChanged();
        return Result<void>::Success();
    }

    // 넣지 못하면 앞 선택도 지우지 않는다.
    auto added = selection_.Add(id);
    if (added && mode == SelectMode::Replace) {
        selection_.Clear();
        added = selection_.Add(id);
    }

    SelectionChanged();
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> TrackLaneView::SelectAll() noexcept {
    if (source_ == nullptr) {
        return Result<void>::Success();
    }

    Array<TrackItem> items(allocator_);
    Result<void> selected = Result<void>::Success();
    const usize count = source_->LaneCount();
    for (usize i = 0; selected && i < count; ++i) {
        if (!source_->LaneAt(i).joinsMarkers) {
            selected = source_->ReadItems(i, {-ViewRangeLimit, ViewRangeLimit}, items);
        }
    }

    for (usize i = 0; selected && i < items.Size(); ++i) {
        if (auto added = selection_.Add(items[i].id); !added) {
            selected = Result<void>::Failure(added.Error());
        }
    }

    SelectionChanged();
    return selected;
}

void TrackLaneView::ClearSelection() noexcept {
    if (!selection_.IsEmpty()) {
        selection_.Clear();
        SelectionChanged();
    }
}

Result<void> TrackLaneView::DeleteSelected() noexcept {
    if (gesture_ != Gesture::None) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (source_ == nullptr || selection_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<TrackItemId> removed(allocator_);
    if (auto reserved = removed.TryReserve(selection_.Count()); !reserved) {
        return reserved;
    }

    TrackItem item;
    selection_.ForEach([&](TrackItemId id) noexcept {
        const auto lane = source_->FindItem(id, item);
        if (lane && !item.readOnly && !source_->LaneAt(lane.Value()).readOnly) {
            (void)removed.TryPushBack(id);
        }
    });
    source_->KeepRequired(removed);
    if (removed.IsEmpty()) {
        return Result<void>::Success();
    }

    // 소스는 전부 지우거나 하나도 지우지 않으므로 되돌릴 것이 없다.
    BeginEdit(DeleteItemsText);
    auto done = source_->RemoveItems(removed.View());
    EndEdit(done.IsOk());
    Sync();
    return done;
}

Result<void> TrackLaneView::NudgeSelected(int32 steps) noexcept {
    if (gesture_ != Gesture::None) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (source_ == nullptr || !scale_ || steps == 0) {
        return Result<void>::Success();
    }

    if (auto begun = drag_->Begin(*source_, selection_, TrackItemId::None, TrackItemPart::Body);
        !begun || drag_->IsEmpty()) {
        return begun;
    }

    const TimeFormat& format = scale_->Format();
    const double step =
        format.rate ? format.ShortestStep() : scale_->Range().Size() * NudgeFraction;
    BeginEdit(NudgeItemsText);
    auto moved = drag_->Move(*scale_, {.seconds = step * static_cast<double>(steps)},
                             EditChange::Interactive);
    if (!moved) {
        // 처음 오류를 돌려준다. 되돌리지 못한 것은 기록에 남는다.
        EndDrag(false);
        return moved;
    }

    return FinishDrag(true);
}

const TrackLaneView::ShownItem* TrackLaneView::FindShown(TrackItemId id) const noexcept {
    for (const ShownLane& lane : lanes_) {
        for (const ShownItem& shown : lane.items) {
            if (id != TrackItemId::None && shown.item.id == id) {
                return &shown;
            }
        }
    }

    return nullptr;
}

TrackHit TrackLaneView::HitTest(Vec2 position) const noexcept {
    const Optional<Vec2> local = LocalPoint(*this, position);
    return local ? HitTestLocal(*local) : TrackHit{};
}

Optional<usize> TrackLaneView::FindLane(Vec2 position) const noexcept {
    const Vec2 size = GetGeometry().size;
    const Optional<Vec2> local = LocalPoint(*this, position);
    if (!local || local->x < 0 || local->y < 0 || local->x >= size.x || local->y >= size.y) {
        return {};
    }

    const usize lane = FirstLaneBelow(scroll_ + static_cast<double>(local->y));
    return lane + 1 < laneTops_.Size() ? Optional<usize>(lane) : Optional<usize>();
}

Optional<double> TrackLaneView::FindTime(Vec2 position) const noexcept {
    const Vec2 size = GetGeometry().size;
    const Optional<Vec2> local = LocalPoint(*this, position);
    if (!scale_ || !local || local->x < 0 || local->y < 0 || local->x >= size.x ||
        local->y >= size.y) {
        return {};
    }

    return TimePixels(*scale_, size.x).TimeAt(local->x);
}

usize TrackLaneView::NearestLane(float y) const noexcept {
    const usize lane = FirstLaneBelow(scroll_ + static_cast<double>(y));
    const usize count = laneTops_.IsEmpty() ? 0 : laneTops_.Size() - 1;
    return lane < count ? lane : (count > 0 ? count - 1 : 0);
}

Optional<Box2<float>> TrackLaneView::NameBox(TrackItemId id) const noexcept {
    for (const ShownLane& lane : lanes_) {
        for (const ShownItem& shown : lane.items) {
            if (shown.item.id != id || shown.label < 0) {
                continue;
            }

            Box2<float> box = BoxOf(lane, shown);
            if (shown.item.kind != TrackItemKind::Marker) {
                box.min.x = ContentLeft(lane, shown);
                box.max.x = box.min.x + ContentWidth(shown);
            }

            return box;
        }
    }

    return {};
}

TrackItemPart TrackLaneView::BarPartAt(const ShownLane& lane, const ShownItem& shown,
                                       float x) const noexcept {
    const Box2<float> box = BoxOf(lane, shown);
    const float grip = math::Min(TrackBarGripWidth, (box.max.x - box.min.x) * GripFraction);
    const TrackItemPart part = x >= box.max.x - grip   ? TrackItemPart::End
                               : x <= box.min.x + grip ? TrackItemPart::Start
                                                       : TrackItemPart::Body;
    // 자를 수 없는 막대에는 손잡이가 없다.
    const TrackItemId id = shown.item.id;
    return part == TrackItemPart::Body || lane.style.readOnly || shown.item.readOnly ||
                   source_ == nullptr || !source_->CanMove(id, id, part)
               ? TrackItemPart::Body
               : part;
}

TrackHit TrackLaneView::PressableAt(Vec2 local) const noexcept {
    for (const ShownLane& lane : lanes_) {
        if (lane.style.joinsMarkers && local.y >= lane.top && local.y < lane.top + lane.height) {
            return {};
        }
    }

    return HitTestLocal(local);
}

TrackHit TrackLaneView::HitTestLocal(Vec2 local) const noexcept {
    const Vec2 size = GetGeometry().size;
    if (!scale_ || local.x < 0 || local.y < 0 || local.x >= size.x || local.y >= size.y) {
        return {};
    }

    for (const ShownLane& lane : lanes_) {
        if (local.y < lane.top || local.y >= lane.top + lane.height) {
            continue;
        }

        // 표시, 가장 가까운 키, 키의 이름, 막대의 차례다. 겹치면 위에 그린(뒤의) 것이다.
        TrackHit marker;
        TrackHit key;
        TrackHit name;
        TrackHit bar;
        float nearest = icons::CurveKeySize.x * 0.5f + KeyHitMargin;
        // 단이 하나면 줄의 위아래 어디나 잡힌다.
        const float reach = lane.style.tiers > 1 ? (lane.height - LaneSeparator) /
                                                       static_cast<float>(lane.style.tiers) * 0.5f
                                                 : lane.height;
        for (const ShownItem& shown : lane.items) {
            const TrackItemId id = shown.item.id;
            const Box2<float> box = BoxOf(lane, shown);
            if (math::Abs((box.min.y + box.max.y) * 0.5f - local.y) > reach) {
                continue;
            }

            const bool isOnIcon = shown.showsIcon && IconBoxOf(lane, shown).Contains(local);
            const TrackItemPart body = isOnIcon ? TrackItemPart::Icon : TrackItemPart::Body;
            const bool isInside = local.x >= box.min.x && local.x <= box.max.x;
            switch (shown.item.kind) {
            case TrackItemKind::Key: {
                const float distance = math::Abs((box.min.x + box.max.x) * 0.5f - local.x);
                if (distance <= nearest) {
                    nearest = distance;
                    key = {id, TrackItemPart::Body};
                }

                const Box2<float> named = KeyNameBoxOf(lane, shown);
                if (named.max.x > named.min.x && local.x >= named.min.x && local.x <= named.max.x) {
                    name = {id, body};
                }

                break;
            }
            case TrackItemKind::Marker:
                if (isInside) {
                    marker = {id, body};
                }

                break;
            case TrackItemKind::Bar:
                if (isInside) {
                    bar = {id, isOnIcon ? body : BarPartAt(lane, shown, local.x)};
                }

                break;
            }
        }

        for (const TrackHit& hit : {marker, key, name}) {
            if (hit.id != TrackItemId::None) {
                return hit;
            }
        }

        return bar;
    }

    return {};
}

void TrackLaneView::SetHovered(const TrackHit& hit) noexcept {
    if (hit == hovered_) {
        return;
    }

    // 아이콘은 툴팁이 다르다.
    const bool changed = hit.id != hovered_.id || (hit.part == TrackItemPart::Icon) !=
                                                      (hovered_.part == TrackItemPart::Icon);
    hovered_ = hit;
    if (!changed) {
        return;
    }

    InvalidatePaint();
    // 툴팁을 다시 달아 열린 툴팁을 새 항목으로 바꾼다.
    if (auto reset = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !reset) {
        Log::Warning(LogTrackInput, "The track tooltip could not be updated: {Error}",
                     ErrorCodeName(reset.Error()));
    }
}

bool TrackLaneView::IsDragging() const noexcept {
    return gesture_ == Gesture::Move || gesture_ == Gesture::Marquee;
}

PointerReply TrackLaneView::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, event.position);
    if (!scale_ || !local || GetGeometry().size.x <= 0) {
        return Element::OnPointerEvent(event);
    }

    // 끌기를 시작한 포인터만 그 끌기를 잇고 끝낸다.
    if (gesture_ != Gesture::None && event.type != PointerEventType::Wheel &&
        !grip_.IsFrom(event)) {
        return {.handled = true};
    }

    switch (event.type) {
    case PointerEventType::Wheel:
        if (OnWheel(event, *local)) {
            return {.handled = true};
        }

        break;
    case PointerEventType::Down:
        return OnPress(event, *local);
    case PointerEventType::Move:
        return OnMove(event, *local);
    case PointerEventType::Up:
        return OnRelease(event, *local);
    case PointerEventType::Cancel:
        CancelGesture();
        break;
    }

    return Element::OnPointerEvent(event);
}

bool TrackLaneView::OnWheel(const PointerEvent& event, Vec2 local) noexcept {
    // 끄는 동안 화면이 밀리면 누른 자리가 어긋난다.
    if (gesture_ != Gesture::None) {
        return true;
    }

    if (TimeNavigation::Wheel(*scale_, local.x, GetGeometry().size.x, event.wheel,
                              ModifiersOf(*this, event.userId))) {
        return true;
    }

    // 더 넘길 수 없으면 부모가 받는다.
    const double before = scroll_;
    SetScrollOffset(scroll_ - static_cast<double>(event.wheel * WheelScrollStep));
    if (scroll_ == before) {
        return false;
    }

    onScrolled_.ExecuteIfBound();
    return true;
}

PointerReply TrackLaneView::OnPress(const PointerEvent& event, Vec2 local) noexcept {
    // 이미 누르고 있으면 다른 단추는 무시한다.
    if (gesture_ != Gesture::None) {
        return {.handled = true};
    }

    // 고른 것을 고치는 글자 칸이 선택이 바뀌기 전에 확정하게 초점을 먼저 받는다.
    TakePointerFocus(*this, event.userId);
    grip_ = PointerGrip::Of(event);

    Sync();
    const TrackHit hit = PressableAt(local);
    const double time = TimePixels(*scale_, GetGeometry().size.x).TimeAt(local.x);
    switch (event.button) {
    case input::MouseButton::Left: {
        const SelectMode mode = SelectModeOf(ModifiersOf(*this, event.userId));
        if (event.clickCount == DoubleClickCount && mode == SelectMode::Replace &&
            onDoubleClick_.IsBound()) {
            if (hit.id == TrackItemId::None) {
                ClearSelection();
            } else {
                SelectOrWarn(hit.id, mode);
            }

            // 처리기가 창을 열 수 있으므로 누름을 쥐지 않는다.
            (void)onDoubleClick_.ExecuteIfBound(event, time, hit);
            return {.handled = true};
        }

        isPlainPress_ = mode == SelectMode::Replace;
        if (hit.id == TrackItemId::None) {
            gesture_ = Gesture::PressEmpty;
            break;
        }

        gesture_ = Gesture::PressItem;
        pressItem_ = hit.id;
        pressPart_ = hit.part == TrackItemPart::Icon ? TrackItemPart::Body : hit.part;
        pressLane_ = NearestLane(local.y);
        // 이미 고른 항목을 그냥 누르면 선택을 그대로 두고 함께 끈다.
        if (mode != SelectMode::Replace || !selection_.Contains(hit.id)) {
            SelectOrWarn(hit.id, mode);
        }

        break;
    }
    case input::MouseButton::Right:
        gesture_ = Gesture::Navigate;
        navigation_->Press(local.x);
        break;
    default:
        return Element::OnPointerEvent(event);
    }

    button_ = event.button;
    pressAt_ = local;
    dragAt_ = local;
    pressTime_ = time;
    SetHovered({});
    return {.handled = true, .capture = true};
}

void TrackLaneView::SelectOrWarn(TrackItemId id, SelectMode mode) noexcept {
    if (auto selected = Select(id, mode); !selected) {
        Log::Warning(LogTrackInput, "A timeline item could not be selected: {Error}",
                     ErrorCodeName(selected.Error()));
    }
}

PointerReply TrackLaneView::OnMove(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None) {
        SetHovered(HitTestLocal(local));
        return Element::OnPointerEvent(event);
    }

    dragAt_ = local;
    if (gesture_ == Gesture::Navigate) {
        navigation_->Move(*scale_, local.x, GetGeometry().size.x, ModifiersOf(*this, event.userId));
        return {.handled = true};
    }

    const Vec2 total = local - pressAt_;
    if (total.x * total.x + total.y * total.y >= PointerDragThreshold * PointerDragThreshold) {
        if (gesture_ == Gesture::PressEmpty) {
            gesture_ = Gesture::Marquee;
        } else if (gesture_ == Gesture::PressItem) {
            gesture_ = BeginDrag(pressPart_) ? Gesture::Move : Gesture::PressRefused;
        }
    }

    if (gesture_ == Gesture::Move) {
        UpdateDrag(event);
    } else if (gesture_ == Gesture::Marquee) {
        InvalidatePaint();
    }

    return {.handled = true};
}

bool TrackLaneView::BeginDrag(TrackItemPart part) noexcept {
    if (source_ == nullptr) {
        return false;
    }

    if (auto begun = drag_->Begin(*source_, selection_, pressItem_, part); !begun) {
        Log::Warning(LogTrackInput, "The selected timeline items could not be dragged: {Error}",
                     ErrorCodeName(begun.Error()));
        return false;
    }

    if (drag_->IsEmpty()) {
        return false;
    }

    if (auto read = ReadSnapTimes(); !read) {
        Log::Warning(LogTrackInput, "The snap times of the timeline could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        drag_->Clear();
        snapTimes_.Clear();
        return false;
    }

    BeginEdit(part == TrackItemPart::Body ? Text(MoveItemsText) : Text(TrimItemsText));
    return true;
}

Result<void> TrackLaneView::ReadSnapTimes() noexcept {
    snapTimes_.Clear();
    if (auto read = source_->ReadSnapTimes(pressItem_, snapTimes_); !read) {
        return read;
    }

    // 함께 옮기는 항목의 처음 자리에 붙으면 제자리에서 떨어지지 않는다.
    usize kept = 0;
    for (usize i = 0; i < snapTimes_.Size(); ++i) {
        if (!drag_->Contains(snapTimes_[i].id)) {
            snapTimes_[kept++] = snapTimes_[i];
        }
    }

    return snapTimes_.TryResize(kept);
}

void TrackLaneView::UpdateDrag(const PointerEvent& event) noexcept {
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    TrackDragStep step{.seconds = pixels.TimeAt(dragAt_.x) - pressTime_};
    snapLine_.Reset();
    if (const TrackItemPlace* start = drag_->StartOf(pressItem_); start != nullptr) {
        const Optional<TrackSnap> snap =
            FindTrackSnap(snapTimes_.View(), *start, pressPart_, step.seconds,
                          static_cast<double>(TrackSnapDistance) / pixels.PerSecond(), *scale_);
        if (snap) {
            step.snap = *snap;
            step.snapped = pressItem_;
            snapLine_ = snap->time;
        }
    }

    step.lanes = static_cast<int64>(NearestLane(dragAt_.y)) - static_cast<int64>(pressLane_);
    auto moved = drag_->Move(*scale_, step, EditChange::Interactive);
    if (!moved) {
        // 항목은 앞의 자리에 있다.
        snapLine_.Reset();
    }

    Sync();
    InvalidatePaint();
    if (!moved) {
        Log::Warning(LogTrackInput, "The dragged timeline items could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
        return;
    }

    // 사라진 항목이 선택에서 빠지면 듣는 쪽이 소스를 바꿔 끌기를 끝냈을 수 있다.
    if (gesture_ != Gesture::Move || source_ == nullptr) {
        return;
    }

    // 소스가 자른 뒤의 시간을 본다.
    TrackItem item;
    if (!source_->FindItem(pressItem_, item)) {
        return;
    }

    if (step.snap) {
        const double edge = step.snap->isEnd ? item.end : item.start;
        const double apart = math::Abs(edge - step.snap->time) * pixels.PerSecond();
        // 후보까지 가지 못했다.
        if (apart > SnappedTolerance) {
            snapLine_.Reset();
        }
    }

    if (onDragged_.IsBound()) {
        (void)onDragged_.ExecuteIfBound(event,
                                        pressPart_ == TrackItemPart::End ? item.end : item.start,
                                        TrackHit{pressItem_, pressPart_});
    }
}

Result<void> TrackLaneView::FinishDrag(bool apply) noexcept {
    // 제자리로 돌려놓고 놓으면 바뀐 것이 없으니 기록을 남기지 않는다.
    apply = apply && drag_->HasMoved();
    Result<void> ended = apply ? drag_->Finish() : Result<void>::Success();
    const bool applied = apply && ended;
    if (applied) {
        // 옮긴 자리는 확정됐다. 겹친 키를 못 지워도 편집은 남는다.
        ended = drag_->RemoveOverlapped();
    } else {
        auto restored = drag_->Cancel();
        ended = ended ? Move(restored) : Move(ended);
    }

    drag_->Clear();
    snapTimes_.Clear();
    snapLine_.Reset();
    EndEdit(applied);
    Sync();
    return ended;
}

void TrackLaneView::EndDrag(bool apply) noexcept {
    if (auto ended = FinishDrag(apply); !ended) {
        Log::Error(LogTrackInput, "The timeline drag could not be finished: {Error}",
                   ErrorCodeName(ended.Error()));
    }
}

void TrackLaneView::FinishMarquee(SelectMode mode) noexcept {
    const Vec2 low{math::Min(pressAt_.x, dragAt_.x), math::Min(pressAt_.y, dragAt_.y)};
    const Vec2 high{math::Max(pressAt_.x, dragAt_.x), math::Max(pressAt_.y, dragAt_.y)};
    if (mode == SelectMode::Replace) {
        selection_.Clear();
    }

    Result<void> changed = Result<void>::Success();
    for (const ShownLane& lane : lanes_) {
        if (lane.style.joinsMarkers) {
            continue;
        }

        for (const ShownItem& shown : lane.items) {
            Box2<float> box = BoxOf(lane, shown);
            // 막대와 표시는 닿기만 하면, 키는 가운데가 들어오면 고른다.
            if (shown.item.kind == TrackItemKind::Key) {
                const Vec2 center = (box.min + box.max) * 0.5f;
                box = {center, center};
            }

            if (!changed || box.max.x < low.x || box.min.x > high.x || box.max.y < low.y ||
                box.min.y > high.y) {
                continue;
            }

            const TrackItemId id = shown.item.id;
            if (mode == SelectMode::Remove ||
                (mode == SelectMode::Toggle && selection_.Contains(id))) {
                (void)selection_.Erase(id);
            } else if (auto added = selection_.Add(id); !added) {
                changed = Result<void>::Failure(added.Error());
            }
        }
    }

    if (!changed) {
        Log::Warning(LogTrackInput, "The timeline items could not all be selected: {Error}",
                     ErrorCodeName(changed.Error()));
    }

    SelectionChanged();
}

PointerReply TrackLaneView::OnRelease(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None || event.button != button_) {
        return Element::OnPointerEvent(event);
    }

    const Gesture ended = gesture_;
    const SelectMode mode = SelectModeOf(ModifiersOf(*this, event.userId));
    dragAt_ = local;
    switch (ended) {
    case Gesture::Move:
        UpdateDrag(event);
        // 끌기를 듣는 쪽이 소스를 바꿔 이미 끝냈을 수 있다.
        if (gesture_ == Gesture::Move) {
            gesture_ = Gesture::None;
            EndDrag(true);
        }

        break;
    case Gesture::Marquee:
        gesture_ = Gesture::None;
        FinishMarquee(mode);
        break;
    case Gesture::PressEmpty:
        gesture_ = Gesture::None;
        // 빈 곳을 그냥 누르면 선택을 지운다.
        if (mode == SelectMode::Replace) {
            ClearSelection();
        }

        if (isPlainPress_) {
            onClick_.ExecuteIfBound(event, pressTime_, TrackHit{});
        }

        break;
    case Gesture::PressItem:
        gesture_ = Gesture::None;
        if (isPlainPress_) {
            onClick_.ExecuteIfBound(event, pressTime_, TrackHit{pressItem_, pressPart_});
        }

        break;
    case Gesture::Navigate:
        gesture_ = Gesture::None;
        if (navigation_->Release()) {
            // 메뉴가 가리키는 항목을 고른다. 이미 골랐으면 여럿을 그대로 둔다.
            const TrackHit hit = PressableAt(pressAt_);
            if (hit.id != TrackItemId::None && !selection_.Contains(hit.id)) {
                SelectOrWarn(hit.id, SelectMode::Replace);
            }

            onRightClick_.ExecuteIfBound(event, pressTime_, hit);
        }

        break;
    default:
        gesture_ = Gesture::None;
        break;
    }

    InvalidatePaint();
    return {.handled = true, .releaseCapture = true};
}

void TrackLaneView::CancelGesture() noexcept {
    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    if (ended == Gesture::Move) {
        EndDrag(false);
    } else if (ended == Gesture::Navigate) {
        navigation_->Cancel();
    }

    if (ended != Gesture::None) {
        InvalidatePaint();
    }
}

void TrackLaneView::OnPointerCaptureLost(PointerSource source, uint32 user,
                                         uint32 pointer) noexcept {
    if (grip_.Is(source, user, pointer)) {
        CancelGesture();
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

void TrackLaneView::OnMouseLeave(uint32 user) noexcept {
    SetHovered({});
    Element::OnMouseLeave(user);
}

input::MouseCursor TrackLaneView::QueryMouseCursor(Vec2 position) const noexcept {
    const TrackItemPart part = gesture_ == Gesture::Move || gesture_ == Gesture::PressItem
                                   ? pressPart_
                               : gesture_ == Gesture::None ? HitTest(position).part
                                                           : TrackItemPart::Body;
    return IsBarEnd(part) ? input::MouseCursor::ResizeHorizontal
                          : Element::QueryMouseCursor(position);
}

bool TrackLaneView::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply TrackLaneView::OnKeyEvent(const KeyEvent& key) noexcept {
    if (!scale_ || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    if (gesture_ != Gesture::None) {
        // 끄는 동안 다른 키는 받지 않는다(받은 것으로 해 밖의 단축키도 막는다).
        if (pressed == input::Key::Escape) {
            CancelGesture();
        }

        return KeyReply::Handled();
    }

    const ModifierKeys keys = ModifiersOf(*this, key.user);
    const bool plain = !keys.shift && !keys.control && !keys.alt;
    const bool control = keys.control && !keys.shift && !keys.alt;
    Result<void> done = Result<void>::Success();
    if (control && pressed == input::Key::A) {
        done = SelectAll();
    } else if (!selection_.IsEmpty() && ((plain && pressed == input::Key::Escape) ||
                                         (control && pressed == input::Key::D))) {
        ClearSelection();
    } else if (!selection_.IsEmpty() && plain && pressed == input::Key::Delete) {
        done = DeleteSelected();
    } else if (!selection_.IsEmpty() && control &&
               (pressed == input::Key::Left || pressed == input::Key::Right)) {
        done = NudgeSelected(pressed == input::Key::Left ? -1 : 1);
    } else {
        // 할 일이 없는 키는 밖으로 보낸다. 기본 처리에 맡기면 화살표가 창의 단축키보다 먼저 초점을
        // 옮긴다.
        return KeyReply::Unhandled();
    }

    if (!done) {
        Log::Warning(LogTrackInput, "The timeline command failed: {Error}",
                     ErrorCodeName(done.Error()));
    }

    return KeyReply::Handled();
}

} // namespace rocks::ui
