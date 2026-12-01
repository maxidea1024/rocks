#include <Core/Diagnostics/Log.h>
#include <UiCore/DragEvent.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>

// 끌어 놓기 라우팅이다(Docs/Design/UiToolkit 29.3절): 감지(누름 reply의 detectDrag → 문턱을 넘는
// 이동 → OnDragDetected), 시작(capture 풀기·hover 지우기·Enter·장식), 이동(경로 Leave·Enter, Over
// bubble, OnDragged), 놓기(상태를 먼저 비운 뒤 OnDrop bubble → Leave → OnDropped), 취소.

namespace rocks::ui {

namespace {

constexpr LogCategory LogDragDrop{"UiFramework.DragDrop"};

// 끌기 장식 층이다(29.4절). 호스트 Overlay 전체를 받고 내용만 커서 + 오프셋 자리에 원하는 크기로
// 놓는다. 맞힘·접근성에서 빠진다. 작업 영역 맞춤·뒤집기는 하지 않는다(창 경계에서 잘린다).
class DragDecoratorLayer final : public Element {
    ROCKS_UI_ELEMENT(DragDecoratorLayer, Element)

public:
    DragDecoratorLayer(Allocator& allocator, Vec2 point) noexcept
        : Element(allocator), point_(point) {
        SetVisibility(Visibility::HitTestInvisible);
    }

    void SetPoint(Vec2 point) noexcept {
        if (point != point_) {
            point_ = point;
            InvalidateArrangement();
        }
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {};
    }

    Result<void> Arrange(const Geometry& area) noexcept override {
        SetGeometry(area);
        auto* child = ChildAt(0);
        if (!child) {
            return Result<void>::Success();
        }

        AffineTransform2D inverse;
        if (!area.render.TryInverse(inverse)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 내용이 바뀌면(OnDragged) 자식이 원하는 크기를 무효화해 다시 측정된다.
        const Vec2 local = inverse.Apply(point_);
        return child->ArrangeIfNeeded(
            area.MakeChild(child->GetDesiredSize(), {1, 0, 0, 1, local.x, local.y}, {}, {}));
    }

private:
    Vec2 point_;
};

// 입력 종류별 감지 문턱이다(29.1절 — 마우스·펜 5, 터치 10).
float DragThreshold(PointerSource source) noexcept {
    return source == PointerSource::Touch ? TouchDragThreshold : PointerDragThreshold;
}

} // namespace

usize Application::FindDrag(PointerSource source, uint32 user, uint32 pointer) const noexcept {
    for (usize i = 0; i < drags_.Size(); ++i) {
        if (drags_[i].source == source && drags_[i].user == user && drags_[i].pointer == pointer) {
            return i;
        }
    }

    return drags_.Size();
}

usize Application::FindUserDrag(uint32 user) const noexcept {
    for (usize i = 0; i < drags_.Size(); ++i) {
        if (drags_[i].user == user) {
            return i;
        }
    }

    return drags_.Size();
}

bool Application::IsDragging(uint32 user) const noexcept {
    return FindUserDrag(user) < drags_.Size();
}

DragOperation* Application::ActiveDrag(uint32 user) const noexcept {
    const usize index = FindUserDrag(user);
    return index < drags_.Size() ? drags_[index].operation.Get() : nullptr;
}

void Application::CancelDrag(uint32 user) noexcept {
    const usize index = FindUserDrag(user);
    if (index < drags_.Size()) {
        EndDrag(index, DragEndReason::Cancelled, nullptr, true);
    }
}

void Application::ClearDragDetect(PointerSource source, uint32 user, uint32 pointer,
                                  Optional<input::MouseButton> button) noexcept {
    for (usize i = 0; i < dragDetects_.Size();) {
        const DragDetect& detect = dragDetects_[i];
        if (detect.source == source && detect.user == user && detect.pointer == pointer &&
            (!button || detect.button == *button)) {
            (void)dragDetects_.TryRemoveAt(i);
        } else {
            ++i;
        }
    }
}

void Application::RecordDragDetect(const PointerEvent& event,
                                   const SharedPtr<Element>& target) noexcept {
    // 끌기 중인 사용자에게는 감지를 두지 않는다(UE SlateApplication.cpp 5695행).
    if (IsDragging(event.userId)) {
        return;
    }

    ClearDragDetect(event.source, event.userId, event.pointerId);
    auto added = dragDetects_.TryPushBack({event.source, event.userId, event.pointerId,
                                           event.button, WeakPtr<Element>(target), event.position});
    if (!added) {
        Log::Warning(LogDragDrop, "Drag detection could not be recorded: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

Result<bool> Application::DetectDrag(const PointerEvent& event,
                                     const SharedPtr<Element>& root) noexcept {
    for (usize i = 0; i < dragDetects_.Size(); ++i) {
        const DragDetect& detect = dragDetects_[i];
        if (detect.source != event.source || detect.user != event.userId ||
            detect.pointer != event.pointerId) {
            continue;
        }

        // 문턱은 엄격히 넘어야 한다(UE SlateUser.cpp 1225행).
        const Vec2 moved = event.position - detect.pressPosition;
        const float threshold = DragThreshold(event.source);
        if (moved.x * moved.x + moved.y * moved.y <= threshold * threshold) {
            return Result<bool>::Success(false);
        }

        const SharedPtr<Element> target = detect.target.Lock();
        const input::MouseButton button = detect.button;
        (void)dragDetects_.TryRemoveAt(i);
        if (!target || !IsFocusablePath(target.Get()) || !target->IsWithin(*root)) {
            return Result<bool>::Success(false);
        }

        // 감지는 라우팅보다 먼저, 감지 요소에 직접 부른다(UE 5705–5728행).
        PointerEvent detected = event;
        detected.button = button;
        PointerReply reply = target->OnDragDetected(detected);
        if (!reply.beginDrag) {
            return Result<bool>::Success(false);
        }

        if (!reply.handled) {
            Log::Warning(LogDragDrop,
                         "A drag operation was returned by an unhandled OnDragDetected reply; "
                         "it is discarded");
            return Result<bool>::Success(false);
        }

        auto begun = BeginDrag(detected, Move(reply.beginDrag), root);
        if (!begun) {
            return Result<bool>::Failure(begun.Error());
        }

        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<void> Application::BeginDrag(const PointerEvent& event, SharedPtr<DragOperation>&& operation,
                                    const SharedPtr<Element>& root) noexcept {
    if (!operation) {
        return Result<void>::Success();
    }

    if (IsDragging(event.userId)) {
        Log::Warning(LogDragDrop, "User {User} is already dragging; the new drag is discarded",
                     event.userId);
        return Result<void>::Success();
    }

    ClearDragDetect(event.source, event.userId, event.pointerId);
    // 시작하면 그 포인터 capture를 풀고(UE와 같다) hover 경로에 Leave를 보낸다(UE 3455행).
    ReleaseCapture(event.source, event.userId, event.pointerId);
    if (event.source == PointerSource::Mouse) {
        ClearHover(event.userId);
    } else {
        CloseToolTip(event.userId);
    }

    auto added = drags_.TryPushBack({event.source,
                                     event.userId,
                                     event.pointerId,
                                     event.button,
                                     Move(operation),
                                     Array<WeakPtr<Element>>(allocator_),
                                     {},
                                     event.position,
                                     DragOverReply::Unhandled});
    if (!added) {
        return added;
    }

    ++dragVersion_;
    UpdateDragPath(event.source, event.userId, event.pointerId, event.position, root);
    if (FindDrag(event.source, event.userId, event.pointerId) < drags_.Size()) {
        auto decorated = AttachDragDecorator(event.source, event.userId, event.pointerId);
        if (!decorated) {
            Log::Warning(LogDragDrop,
                         "The drag decorator could not be attached: {Error}; dragging without it",
                         ErrorCodeName(decorated.Error()));
        }
    }

    return Result<void>::Success();
}

DragEvent Application::MakeDragEvent(const DragState& drag,
                                     const PointerEvent& pointer) const noexcept {
    uint8 mask = 0;
    for (const auto& user : modifiers_) {
        if (user.userId == drag.user) {
            mask = user.mask;
            break;
        }
    }

    return DragEvent{pointer, ChordFromModifiers(input::Key::None, mask), drag.operation};
}

void Application::UpdateDragPath(PointerSource source, uint32 user, uint32 pointer, Vec2 position,
                                 const SharedPtr<Element>& root) noexcept {
    usize index = FindDrag(source, user, pointer);
    if (index == drags_.Size()) {
        return;
    }

    const uint64 version = dragVersion_;
    DragState& drag = drags_[index];
    drag.position = position;
    const PointerEvent moved{PointerEventType::Move, position, pointer, user, source, drag.button};
    const DragEvent event = MakeDragEvent(drag, moved);
    Array<SharedPtr<Element>> path(allocator_);
    // hit grid가 무효인 프레임(루트를 막 감싼 프레임 등)에는 경로를 바꾸지 않는다 — 빈 경로로 보고
    // Leave를 보내지 않는다(29.3절).
    if (root && hitGrid_.HasSnapshot()) {
        const SharedPtr<Element> hit = hitGrid_.Find(position, *root);
        Array<WeakPtr<Element>> next(allocator_);
        auto built = hit ? BuildPath(hit.Get(), root, path) : Result<void>::Success();
        if (built) {
            built = next.TryReserve(path.Size());
        }

        if (!built) {
            Log::Error(LogDragDrop,
                       "The drag path could not be built: {Error}; the drag is cancelled",
                       ErrorCodeName(built.Error()));
            EndDrag(index, DragEndReason::Cancelled, nullptr, true);
            return;
        }

        for (const auto& item : path) {
            (void)next.TryPushBack(WeakPtr<Element>(item));
        }

        auto previous = Move(drag.path);
        drag.path = Move(next);
        usize exits = previous.Size();
        usize enters = path.Size();
        while (exits && enters && previous[exits - 1].Lock() == path[enters - 1]) {
            --exits;
            --enters;
        }

        // 빠진 요소는 안쪽부터 Leave, 새 요소는 바깥부터 Enter다(분리된 요소에는 보내지 않는다).
        for (usize i = 0; i < exits && version == dragVersion_; ++i) {
            if (auto item = previous[i].Lock(); item && IsFocusablePath(item.Get())) {
                item->OnDragLeave(event);
            }
        }

        while (enters && version == dragVersion_) {
            const SharedPtr<Element>& item = path[--enters];
            if (IsFocusablePath(item.Get())) {
                item->OnDragEnter(event);
            }
        }
    } else {
        auto reserved = path.TryReserve(drag.path.Size());
        if (!reserved) {
            Log::Error(LogDragDrop,
                       "The drag path could not be read: {Error}; the drag is cancelled",
                       ErrorCodeName(reserved.Error()));
            EndDrag(index, DragEndReason::Cancelled, nullptr, true);
            return;
        }

        for (const auto& weak : drag.path) {
            if (auto item = weak.Lock()) {
                (void)path.TryPushBack(Move(item));
            }
        }
    }

    // 안쪽부터 Over를 bubble해 Unhandled가 아닌 응답에서 멈춘다.
    DragOverReply over = DragOverReply::Unhandled;
    for (usize i = 0; i < path.Size() && version == dragVersion_; ++i) {
        if (!IsFocusablePath(path[i].Get())) {
            continue;
        }

        over = path[i]->OnDragOver(event);
        if (over != DragOverReply::Unhandled) {
            break;
        }
    }

    if (version != dragVersion_) {
        return;
    }

    index = FindDrag(source, user, pointer);
    if (index < drags_.Size()) {
        drags_[index].over = over;
    }
}

Result<bool> Application::RouteDragPointer(const PointerEvent& event,
                                           const SharedPtr<Element>& root) noexcept {
    usize index = FindDrag(event.source, event.userId, event.pointerId);
    if (index == drags_.Size()) {
        return Result<bool>::Success(false);
    }

    if (event.type == PointerEventType::Cancel) {
        EndDrag(index, DragEndReason::Cancelled, nullptr, true);
        return Result<bool>::Success(true);
    }

    // 끌기를 시작한 버튼의 놓음만 놓기다. 다른 버튼의 놓음은 무시한다(29.1절).
    if (event.type == PointerEventType::Up) {
        if (event.button != drags_[index].button) {
            return Result<bool>::Success(false);
        }

        UpdateDragPath(event.source, event.userId, event.pointerId, event.position, root);
        index = FindDrag(event.source, event.userId, event.pointerId);
        if (index < drags_.Size()) {
            EndDrag(index, DragEndReason::NotHandled, &event, true);
        }

        return Result<bool>::Success(true);
    }

    UpdateDragPath(event.source, event.userId, event.pointerId, event.position, root);
    index = FindDrag(event.source, event.userId, event.pointerId);
    if (index == drags_.Size()) {
        return Result<bool>::Success(true);
    }

    DragState& drag = drags_[index];
    if (drag.layer) {
        StaticElementCast<DragDecoratorLayer>(*drag.layer)
            .SetPoint(event.position + drag.operation->DecoratorOffset());
    }

    const SharedPtr<DragOperation> operation = drag.operation;
    operation->OnDragged(MakeDragEvent(drag, event));
    return Result<bool>::Success(true);
}

void Application::EndDrag(usize index, DragEndReason reason, const PointerEvent* event,
                          bool restoreHover) noexcept {
    // 상태를 먼저 비운다(UE 5616–5619행 — 콜백 안의 CancelDrag·새 끌기가 두 번 끝내지 않는다).
    DragState drag = Move(drags_[index]);
    (void)drags_.TryRemoveAt(index);
    const uint64 version = ++dragVersion_;
    ClearDragDetect(drag.source, drag.user, drag.pointer);

    Array<SharedPtr<Element>> path(allocator_);
    if (auto reserved = path.TryReserve(drag.path.Size()); !reserved) {
        Log::Error(LogDragDrop,
                   "The drag path could not be read when the drag ended: {Error}; no drop or "
                   "leave is delivered",
                   ErrorCodeName(reserved.Error()));
    } else {
        for (const auto& weak : drag.path) {
            if (auto item = weak.Lock()) {
                (void)path.TryPushBack(Move(item));
            }
        }
    }

    const PointerEvent pointer = event ? *event : PointerEvent{PointerEventType::Cancel,
                                                               drag.position,
                                                               drag.pointer,
                                                               drag.user,
                                                               drag.source,
                                                               drag.button};
    const DragEvent dragEvent = MakeDragEvent(drag, pointer);
    DragEndReason ended = reason;
    if (reason != DragEndReason::Cancelled) {
        // 안쪽부터 OnDrop을 bubble한다. 콜백이 새 끌기를 시작하면 남은 bubble을 멈춘다.
        bool handled = false;
        for (usize i = 0; i < path.Size() && !handled && version == dragVersion_; ++i) {
            if (IsFocusablePath(path[i].Get())) {
                handled = path[i]->OnDrop(dragEvent);
            }
        }

        ended = handled ? DragEndReason::Dropped : DragEndReason::NotHandled;
    }

    // 놓기·취소 모두 경로 Leave(안쪽부터) → OnDropped다(29.1절).
    for (const auto& item : path) {
        if (IsFocusablePath(item.Get())) {
            item->OnDragLeave(dragEvent);
        }
    }

    drag.operation->OnDropped(ended, ended == DragEndReason::Cancelled ? nullptr : &dragEvent);
    if (drag.layer) {
        if (auto* parent = drag.layer->Parent()) {
            (void)parent->RemoveChild(*drag.layer);
        }

        if (auto* content = drag.layer->ChildAt(0)) {
            (void)drag.layer->RemoveChild(*content);
        }

        ReleaseIdleRootHost();
    }

    // 끝난 위치에서 hover를 다시 구한다(다음 이동을 기다리지 않게).
    if (restoreHover && drag.source == PointerSource::Mouse && root_ && hitGrid_.HasSnapshot() &&
        !IsDragging(drag.user)) {
        const SharedPtr<Element> hit = hitGrid_.Find(pointer.position, *root_);
        if (auto hovered = UpdateHover(drag.user, hit.Get(), root_); !hovered) {
            Log::Warning(LogDragDrop, "Hover could not be restored after a drag: {Error}",
                         ErrorCodeName(hovered.Error()));
        }
    }
}

void Application::CancelDrags(Optional<PointerSource> source) noexcept {
    for (usize i = 0; i < dragDetects_.Size();) {
        if (!source || dragDetects_[i].source == *source) {
            (void)dragDetects_.TryRemoveAt(i);
        } else {
            ++i;
        }
    }

    // 콜백이 새 끌기를 시작해도 끝나도록 처음 수만큼만 돈다.
    for (usize remaining = drags_.Size(); remaining > 0; --remaining) {
        usize index = 0;
        while (index < drags_.Size() && source && drags_[index].source != *source) {
            ++index;
        }

        if (index == drags_.Size()) {
            return;
        }

        EndDrag(index, DragEndReason::Cancelled, nullptr, false);
    }
}

void Application::RefreshDragOver(uint32 user) noexcept {
    const usize index = FindUserDrag(user);
    if (index == drags_.Size()) {
        return;
    }

    const DragState& drag = drags_[index];
    UpdateDragPath(drag.source, drag.user, drag.pointer, drag.position, root_);
}

void Application::AdvanceDrags() noexcept {
    // 장식 층이 트리에서 떨어졌으면(호스트가 닫음) 끌기를 취소한다(29.4절).
    for (usize remaining = drags_.Size(); remaining > 0; --remaining) {
        usize index = 0;
        while (index < drags_.Size() &&
               (!drags_[index].layer || (root_ && drags_[index].layer->IsWithin(*root_)))) {
            ++index;
        }

        if (index == drags_.Size()) {
            return;
        }

        Log::Warning(LogDragDrop,
                     "The drag decorator of user {User} was closed; the drag is cancelled",
                     drags_[index].user);
        drags_[index].layer.Reset();
        EndDrag(index, DragEndReason::Cancelled, nullptr, true);
    }
}

Result<void> Application::AttachDragDecorator(PointerSource source, uint32 user,
                                              uint32 pointer) noexcept {
    usize index = FindDrag(source, user, pointer);
    if (index == drags_.Size() || !root_) {
        return Result<void>::Success();
    }

    const SharedPtr<DragOperation> operation = drags_[index].operation;
    auto made = operation->MakeDecorator(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (!made.Value()) {
        return Result<void>::Success();
    }

    index = FindDrag(source, user, pointer);
    if (index == drags_.Size() || !root_) {
        return Result<void>::Success();
    }

    auto layer = SharedPtr<DragDecoratorLayer>::TryMake(
        allocator_, allocator_, drags_[index].position + operation->DecoratorOffset());
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    auto added = layer.Value()->TryAddChild(made.Value());
    if (added) {
        added = layer.Value()->SetAccessibility({}, {}, AccessibleBehavior::Excluded,
                                                AccessibleBehavior::Excluded, false);
    }

    if (!added) {
        return added;
    }

    // 루트를 anchor로 둔다(끄는 행이 접혀도 닫히지 않는다). 닫기 대상이 아니다(29.4절).
    const PopupRequest popup{layer.Value(), root_, [](Element&) noexcept {}, true, false};
    auto attached = root_->AttachPopupLayer(popup);
    if (!attached && (attached.Error() == ErrorCode::NotFound ||
                      attached.Error() == ErrorCode::InvalidArgument)) {
        attached = WrapRootForPopup(popup);
    }

    if (!attached) {
        (void)layer.Value()->RemoveChild(*made.Value());
        return attached;
    }

    drags_[index].layer = layer.Value();
    return Result<void>::Success();
}

} // namespace rocks::ui
