#include "../Editing/ElementInput.h"
#include "../Editing/LabelPool.h"
#include "TimeNavigation.h"
#include "TimePixels.h"
#include "TrackItemDrag.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTrackInput{"ToolElements.Time"};
// 키 그림 밖으로 이만큼까지 잡힌다.
constexpr float KeyHitMargin = 2;
// 막대 끝 손잡이는 막대 폭의 이 비율을 넘지 않는다.
constexpr float GripFraction = 0.25f;
// 프레임이 없을 때 한 칸 옮기기가 보이는 폭에서 차지하는 비율이다.
constexpr double NudgeFraction = 0.01;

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
    onSelectionChanged_ = Move(handler);
}

void TrackLaneView::SetOnRightClick(ClickHandler&& handler) noexcept {
    onRightClick_ = Move(handler);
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
        selected = source_->ReadItems(i, {-ViewRangeLimit, ViewRangeLimit}, items);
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

    if (auto begun = drag_->Begin(*source_, selection_, TrackItemPart::Body);
        !begun || drag_->IsEmpty()) {
        return begun;
    }

    const TimeFormat& format = scale_->Format();
    const double step =
        format.rate ? format.ShortestStep() : scale_->Range().Size() * NudgeFraction;
    BeginEdit(NudgeItemsText);
    auto moved = drag_->Move(*scale_, step * static_cast<double>(steps), EditChange::Interactive);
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

TrackHit TrackLaneView::HitTestLocal(Vec2 local) const noexcept {
    const Vec2 size = GetGeometry().size;
    if (!scale_ || local.x < 0 || local.y < 0 || local.x >= size.x || local.y >= size.y) {
        return {};
    }

    for (const ShownLane& lane : lanes_) {
        if (local.y < lane.top || local.y >= lane.top + lane.height) {
            continue;
        }

        // 가장 가까운 키, 다음은 위에 그린(뒤의) 막대다.
        TrackHit bar;
        TrackHit key;
        float nearest = icons::CurveKeySize.x * 0.5f + KeyHitMargin;
        for (const ShownItem& shown : lane.items) {
            const Box2<float> box = BoxOf(lane, shown.item);
            if (shown.item.kind == TrackItemKind::Key) {
                const float distance = math::Abs((box.min.x + box.max.x) * 0.5f - local.x);
                if (distance <= nearest) {
                    nearest = distance;
                    key = {shown.item.id, TrackItemPart::Body};
                }

                continue;
            }

            if (local.x < box.min.x || local.x > box.max.x) {
                continue;
            }

            bar = {shown.item.id, TrackItemPart::Body};
            const float grip = math::Min(TrackBarGripWidth, (box.max.x - box.min.x) * GripFraction);
            if (lane.readOnly || shown.item.readOnly) {
                continue;
            }

            if (local.x >= box.max.x - grip) {
                bar.part = TrackItemPart::End;
            } else if (local.x <= box.min.x + grip) {
                bar.part = TrackItemPart::Start;
            }
        }

        return key.id != TrackItemId::None ? key : bar;
    }

    return {};
}

void TrackLaneView::SetHovered(const TrackHit& hit) noexcept {
    if (hit == hovered_) {
        return;
    }

    const bool changed = hit.id != hovered_.id;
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
    const TrackHit hit = HitTestLocal(local);
    switch (event.button) {
    case input::MouseButton::Left: {
        if (hit.id == TrackItemId::None) {
            gesture_ = Gesture::PressEmpty;
            break;
        }

        gesture_ = Gesture::PressItem;
        pressPart_ = hit.part;
        const SelectMode mode = SelectModeOf(ModifiersOf(*this, event.userId));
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
    pressTime_ = TimePixels(*scale_, GetGeometry().size.x).TimeAt(local.x);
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
        } else if (gesture_ == Gesture::PressItem && BeginDrag(pressPart_)) {
            gesture_ = Gesture::Move;
        }
    }

    if (gesture_ == Gesture::Move) {
        UpdateDrag();
    } else if (gesture_ == Gesture::Marquee) {
        InvalidatePaint();
    }

    return {.handled = true};
}

bool TrackLaneView::BeginDrag(TrackItemPart part) noexcept {
    if (source_ == nullptr) {
        return false;
    }

    if (auto begun = drag_->Begin(*source_, selection_, part); !begun) {
        Log::Warning(LogTrackInput, "The selected timeline items could not be dragged: {Error}",
                     ErrorCodeName(begun.Error()));
        return false;
    }

    if (drag_->IsEmpty()) {
        return false;
    }

    BeginEdit(part == TrackItemPart::Body ? Text(MoveItemsText) : Text(TrimItemsText));
    return true;
}

void TrackLaneView::UpdateDrag() noexcept {
    const double seconds = TimePixels(*scale_, GetGeometry().size.x).TimeAt(dragAt_.x) - pressTime_;
    if (auto moved = drag_->Move(*scale_, seconds, EditChange::Interactive); !moved) {
        Log::Warning(LogTrackInput, "The dragged timeline items could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
    }

    Sync();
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
        for (const ShownItem& shown : lane.items) {
            Box2<float> box = BoxOf(lane, shown.item);
            // 막대는 닿기만 하면, 키는 가운데가 들어오면 고른다.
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
        UpdateDrag();
        gesture_ = Gesture::None;
        EndDrag(true);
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

        break;
    case Gesture::Navigate:
        gesture_ = Gesture::None;
        if (navigation_->Release()) {
            // 메뉴가 가리키는 항목을 고른다. 이미 골랐으면 여럿을 그대로 둔다.
            const TrackHit hit = HitTestLocal(pressAt_);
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
    return part != TrackItemPart::Body ? input::MouseCursor::ResizeHorizontal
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
        // 할 일이 없는 키는 밖으로 보낸다.
        return Element::OnKeyEvent(key);
    }

    if (!done) {
        Log::Warning(LogTrackInput, "The timeline command failed: {Error}",
                     ErrorCodeName(done.Error()));
    }

    return KeyReply::Handled();
}

} // namespace rocks::ui
