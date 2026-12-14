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

// 끌기 장식 층이다(29.4절 — ToolTipLayer처럼 이 파일 안 도우미 요소). 호스트 Overlay 전체를 받고
// 내용만 커서 + 오프셋 자리에 원하는 크기로 놓는다. 맞힘·접근성에서 빠진다. 작업 영역 맞춤·
// 뒤집기는 하지 않는다(창 경계에서 잘린다).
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
    // 외부(OS) 끌기는 사용자 끌기가 아니다(36.10절).
    for (usize i = 0; i < drags_.Size(); ++i) {
        if (drags_[i].user == user && !drags_[i].external) {
            return i;
        }
    }

    return drags_.Size();
}

bool Application::IsActiveDrag(PointerSource source, uint32 user, uint32 pointer,
                               uint64 id) const noexcept {
    const usize index = FindDrag(source, user, pointer);
    return index < drags_.Size() && drags_[index].id == id;
}

bool Application::IsDragging(uint32 user) const noexcept {
    return FindUserDrag(user) < drags_.Size();
}

namespace {

// 요소 주소 키다(후보 자리 찾기).
usize CandidateKey(const Element& element) noexcept {
    return reinterpret_cast<usize>(&element);
}

} // namespace

bool Application::HasDragSession() const noexcept {
    return !drags_.IsEmpty();
}

bool Application::EvaluateDragCandidate(usize index) noexcept {
    DragCandidate& entry = dragCandidates_[index];
    auto target = entry.element.Lock();
    if (!target) {
        return false;
    }

    // 세션마다 후보(위치 무관 수락)·활성·거부(그 세션의 Over 응답 대상)를 구해 가장 큰 값을 쓴다
    // (36.10절 — 활성 > 거부 > 후보).
    DropHintState hint = DropHintState::None;
    for (usize i = 0; dropHintsEnabled_ && i < drags_.Size(); ++i) {
        const DragState& drag = drags_[i];
        const auto root = DragRoot(drag);
        if (!root || !target->IsInputPathActive(*root, true, true)) {
            continue;
        }

        DropHintState state = DropHintState::None;
        if (drag.over != DragOverReply::Unhandled && drag.overTarget.Lock().Get() == target.Get()) {
            state = drag.over == DragOverReply::Accept ? DropHintState::Active
                                                       : DropHintState::Rejected;
        } else if (target->CanAcceptDragCandidate(*drag.operation)) {
            state = DropHintState::Candidate;
        }

        hint = state > hint ? state : hint;
    }

    if (entry.hint == hint) {
        return false;
    }

    const bool wasShown = entry.hint != DropHintState::None;
    const bool shown = hint != DropHintState::None;
    entry.hint = hint;
    visibleDragCandidates_ += shown && !wasShown ? 1 : 0;
    visibleDragCandidates_ -= wasShown && !shown ? 1 : 0;
    // 통지가 등록·해제할 수 있다 — entry를 이 뒤로 쓰지 않는다.
    target->OnDropHintChanged(hint);
    return true;
}

void Application::EvaluateDragCandidateAt(const Element* element) noexcept {
    if (!element) {
        return;
    }

    if (refreshingDragCandidates_) {
        dragCandidatesDirty_ = true;
        return;
    }

    if (const usize* found = dragCandidateIndex_.Find(CandidateKey(*element))) {
        refreshingDragCandidates_ = true;
        // 바뀜 여부는 쓰지 않는다 — 통지 안의 갱신 요청은 아래 dirty로 본다.
        (void)EvaluateDragCandidate(*found);
        refreshingDragCandidates_ = false;
        // 통지 안에서 등록·해제·갱신 요청이 있었으면 전체를 다시 돈다.
        if (dragCandidatesDirty_) {
            RefreshDragCandidates();
        }
    }
}

void Application::SetDropHintsEnabled(bool enabled) noexcept {
    if (dropHintsEnabled_ != enabled) {
        dropHintsEnabled_ = enabled;
        RefreshDragCandidates();
    }
}

bool Application::DropHintsEnabled() const noexcept {
    return dropHintsEnabled_;
}

void Application::SyncDropInputPath() noexcept {
    const uint64 revision = host_ ? host_->InputPathRevision() : 0;
    if (revision == seenInputPathRevision_) {
        return;
    }

    seenInputPathRevision_ = revision;
    // 끄는 세션도 표시 중인 후보도 없으면 볼 것이 없다(트리 바뀜이 비용을 만들지 않는다 — 36.4절).
    if (!HasDragSession() && visibleDragCandidates_ == 0) {
        return;
    }

    RefreshDragCandidates();
    dragPathsStale_ = !drags_.IsEmpty();
}

void Application::RefreshStaleDragPaths() noexcept {
    if (!dragPathsStale_) {
        return;
    }

    dragPathsStale_ = false;
    // 콜백이 끌기를 끝내거나 새로 시작할 수 있어 처음 끌기들의 번호를 들고 하나씩 다시 찾는다.
    struct Pending {
        PointerSource source;
        uint32 user;
        uint32 pointer;
        uint64 id;
    };
    Array<Pending> pending(allocator_);
    if (auto reserved = pending.TryReserve(drags_.Size()); !reserved) {
        Log::Warning(LogDragDrop, "Drag paths could not be refreshed: {Error}",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const DragState& drag : drags_) {
        (void)pending.TryPushBack({drag.source, drag.user, drag.pointer, drag.id});
    }

    for (const Pending& item : pending) {
        const usize index = FindDrag(item.source, item.user, item.pointer);
        if (index < drags_.Size() && drags_[index].id == item.id) {
            UpdateDragPath(item.source, item.user, item.pointer, drags_[index].position);
        }
    }
}

void Application::RemoveDragCandidateAt(usize index) noexcept {
    const usize last = dragCandidates_.Size() - 1;
    if (dragCandidates_[index].hint != DropHintState::None) {
        --visibleDragCandidates_;
    }

    if (!dragCandidateIndex_.Erase(CandidateKey(*dragCandidates_[index].address))) {
        Log::Error(LogDragDrop, "A drag candidate was missing from its index");
    }

    if (index != last) {
        dragCandidates_[index] = Move(dragCandidates_[last]);
        if (usize* moved =
                dragCandidateIndex_.Find(CandidateKey(*dragCandidates_[index].address))) {
            *moved = index;
        }
    }

    if (!dragCandidates_.TryPopBack()) {
        Log::Error(LogDragDrop, "A drag candidate could not be removed");
    }
}

Result<void> Application::RegisterDragCandidate(const SharedPtr<Element>& element) noexcept {
    if (!element) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize key = CandidateKey(*element);
    if (const usize* found = dragCandidateIndex_.Find(key)) {
        const usize index = *found;
        DragCandidate& entry = dragCandidates_[index];
        if (entry.element.Lock().Get() == element.Get()) {
            return Result<void>::Success();
        }

        // 사라진 요소의 자리에 같은 주소로 새 요소가 왔다 — 자리를 새 요소로 바꾼다.
        if (entry.hint != DropHintState::None) {
            entry.hint = DropHintState::None;
            --visibleDragCandidates_;
        }

        entry.element = WeakPtr<Element>(element);
    } else {
        auto indexed = dragCandidateIndex_.Insert(key, dragCandidates_.Size());
        if (!indexed) {
            return Result<void>::Failure(indexed.Error());
        }

        auto added = dragCandidates_.TryPushBack(
            {WeakPtr<Element>(element), element.Get(), DropHintState::None});
        if (!added) {
            (void)dragCandidateIndex_.Erase(key);
            return added;
        }
    }

    // 끄는 세션이 있으면 새 후보만 판정한다(전체 갱신을 돌지 않는다 — 36.4절).
    if (HasDragSession()) {
        if (const usize* index = dragCandidateIndex_.Find(key)) {
            // 바뀌었으면 통지가 이미 갔다(돌려준 값은 갱신 반복용이다).
            (void)EvaluateDragCandidate(*index);
        }
    }

    return Result<void>::Success();
}

void Application::UnregisterDragCandidate(const Element& element) noexcept {
    const usize* found = dragCandidateIndex_.Find(CandidateKey(element));
    if (!found) {
        return;
    }

    // 지운 뒤 통지한다(통지 안에서 등록·해제해도 자리가 어긋나지 않는다).
    const usize index = *found;
    auto target = dragCandidates_[index].element.Lock();
    const bool notify = target && dragCandidates_[index].hint != DropHintState::None;
    RemoveDragCandidateAt(index);
    if (refreshingDragCandidates_) {
        dragCandidatesDirty_ = true;
    }

    if (notify) {
        target->OnDropHintChanged(DropHintState::None);
    }
}

void Application::RefreshDragCandidates() noexcept {
    if (refreshingDragCandidates_) {
        dragCandidatesDirty_ = true;
        return;
    }

    // 끄는 세션도 보이는 후보도 없으면 바꿀 것이 없다(대량 등록이 전체 갱신을 돌지 않는다).
    if (!HasDragSession() && visibleDragCandidates_ == 0) {
        return;
    }

    refreshingDragCandidates_ = true;
    do {
        dragCandidatesDirty_ = false;
        for (usize i = 0; i < dragCandidates_.Size();) {
            if (!dragCandidates_[i].element.Lock()) {
                RemoveDragCandidateAt(i);
                continue;
            }

            if (EvaluateDragCandidate(i) && dragCandidatesDirty_) {
                break;
            }

            ++i;
        }
    } while (dragCandidatesDirty_);
    refreshingDragCandidates_ = false;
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

SharedPtr<Element> Application::DragRoot(const DragState& drag) const noexcept {
    return drag.scoped ? drag.scope.Lock() : root_;
}

bool Application::IsDragPointerEvent(const PointerEvent& event) const noexcept {
    const usize index = FindDrag(event.source, event.userId, event.pointerId);
    if (index == drags_.Size()) {
        return false;
    }

    return event.type == PointerEventType::Move || event.type == PointerEventType::Cancel ||
           (event.type == PointerEventType::Up && event.button == drags_[index].button);
}

void Application::DiscardDrag(SharedPtr<DragOperation>&& operation, StringView reason) noexcept {
    // 원천이 시작 때 한 일(예: 테마 견본 빼기)을 되돌리게 끝을 알린다(29.2절).
    Log::Warning(LogDragDrop, "A drag operation was discarded: {Reason}", reason);
    const SharedPtr<DragOperation> discarded = Move(operation);
    if (discarded) {
        discarded->OnDropped(DragEndReason::Cancelled, nullptr);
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
    // 끌기 중인 사용자에게는 감지를 두지 않는다(UE SlateApplication.cpp 5694행).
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

        // 그 사이 이 사용자가 다른 포인터로 끌기 시작했으면 감지하지 않는다(UE 5694행 — 이동
        // 시점에 본다).
        if (IsDragging(event.userId)) {
            (void)dragDetects_.TryRemoveAt(i);
            return Result<bool>::Success(false);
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
            DiscardDrag(Move(reply.beginDrag),
                        "it was returned by an unhandled OnDragDetected reply");
            return Result<bool>::Success(false);
        }

        auto begun = BeginDrag(detected, Move(reply.beginDrag), root);
        if (!begun) {
            return Result<bool>::Failure(begun.Error());
        }

        return Result<bool>::Success(IsDragging(event.userId));
    }

    return Result<bool>::Success(false);
}

Result<void> Application::BeginDrag(const PointerEvent& event, SharedPtr<DragOperation>&& operation,
                                    const SharedPtr<Element>& root) noexcept {
    if (!operation) {
        return Result<void>::Success();
    }

    if (IsDragging(event.userId)) {
        DiscardDrag(Move(operation), "the user is already dragging");
        return Result<void>::Success();
    }

    // 시작하면 그 사용자의 감지를 모두 지운다(한 사용자에 끌기 하나).
    for (usize i = 0; i < dragDetects_.Size();) {
        if (dragDetects_[i].user == event.userId) {
            (void)dragDetects_.TryRemoveAt(i);
        } else {
            ++i;
        }
    }

    // 시작하면 그 포인터 capture를 풀고(UE와 같다) hover 경로에 Leave를 보낸다(UE 3455행).
    ReleaseCapture(event.source, event.userId, event.pointerId);
    if (event.source == PointerSource::Mouse) {
        ClearHover(event.userId);
    } else {
        CloseToolTip(event.userId);
    }

    const bool scoped = root.Get() != root_.Get();
    const uint64 id = nextDragId_++;
    auto reserved = drags_.TryEnsureCapacity(drags_.Size() + 1);
    if (!reserved) {
        DiscardDrag(Move(operation), "the drag state could not be stored");
        return reserved;
    }

    (void)drags_.TryPushBack({event.source,
                              event.userId,
                              event.pointerId,
                              event.button,
                              Move(operation),
                              Array<WeakPtr<Element>>(allocator_),
                              {},
                              event.position,
                              DragOverReply::Unhandled,
                              id,
                              scoped ? WeakPtr<Element>(root) : WeakPtr<Element>{},
                              scoped,
                              {},
                              false});
    RefreshDragCandidates();
    // 장식을 붙이면 루트를 감쌀 수 있어(hit grid 무효) 경로를 먼저 구한다.
    UpdateDragPath(event.source, event.userId, event.pointerId, event.position);
    if (IsActiveDrag(event.source, event.userId, event.pointerId, id)) {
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

void Application::UpdateDragPath(PointerSource source, uint32 user, uint32 pointer,
                                 Vec2 position) noexcept {
    usize index = FindDrag(source, user, pointer);
    if (index == drags_.Size()) {
        return;
    }

    DragState& drag = drags_[index];
    const uint64 id = drag.id;
    const SharedPtr<Element> root = DragRoot(drag);
    if (!root) {
        if (drag.external) {
            Log::Warning(LogDragDrop, "The window has no root; the external drag is cancelled");
        } else {
            Log::Warning(LogDragDrop, "The scope of a drag left the tree; the drag is cancelled");
        }

        EndDrag(index, DragEndReason::Cancelled, nullptr, false);
        return;
    }

    // 트리가 바뀌었으면 후보를 다시 판정한다(36.10절 DT2 — 경로는 아래에서 지금 hit grid로 구한다).
    SyncDropInputPath();
    index = FindDrag(source, user, pointer);
    if (index == drags_.Size() || drags_[index].id != id) {
        return;
    }

    // 후보 통지가 배열을 늘렸을 수 있어 자리를 다시 잡는다.
    DragState& current = drags_[index];
    current.position = position;
    const PointerEvent moved{PointerEventType::Move, position, pointer, user, source,
                             current.button};
    const DragEvent event = MakeDragEvent(current, moved);
    const auto active = [&]() noexcept { return IsActiveDrag(source, user, pointer, id); };
    Array<SharedPtr<Element>> path(allocator_);
    // hit grid가 무효인 프레임(루트를 막 감싼 프레임 등)에는 경로를 바꾸지 않고 지난 경로로 Over를
    // 보낸다(29.3절 — 빈 경로로 보고 Leave를 보내지 않는다).
    if (hitGrid_.HasSnapshot()) {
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

        auto previous = Move(current.path);
        current.path = Move(next);
        usize exits = previous.Size();
        usize enters = path.Size();
        while (exits && enters && previous[exits - 1].Lock() == path[enters - 1]) {
            --exits;
            --enters;
        }

        // 빠진 요소에 Leave, 새 요소에 Enter를 둘 다 안쪽부터 보낸다(UE SlateApplication.cpp 5897행
        // FBubblePolicy, 29장·47.6절). Leave는 숨거나 떨어진 요소에도 살아 있으면 보낸다(끌기
        // 강조를 지울 자리 — UE 5791행 "might not even be in the hierarchy any more", 36.10절).
        for (usize i = 0; i < exits && active(); ++i) {
            if (auto item = previous[i].Lock()) {
                item->OnDragLeave(event);
            }
        }

        for (usize i = 0; i < enters && active(); ++i) {
            const SharedPtr<Element>& item = path[i];
            if (IsFocusablePath(item.Get())) {
                item->OnDragEnter(event);
            }
        }
    } else {
        auto reserved = path.TryReserve(current.path.Size());
        if (!reserved) {
            Log::Error(LogDragDrop,
                       "The drag path could not be read: {Error}; the drag is cancelled",
                       ErrorCodeName(reserved.Error()));
            EndDrag(index, DragEndReason::Cancelled, nullptr, true);
            return;
        }

        for (const auto& weak : current.path) {
            if (auto item = weak.Lock()) {
                (void)path.TryPushBack(Move(item));
            }
        }
    }

    // 안쪽부터 Over를 bubble해 Unhandled가 아닌 응답에서 멈춘다. 응답한 요소가 드롭 표시의
    // 활성·거부 대상이다(36.10절).
    DragOverReply over = DragOverReply::Unhandled;
    SharedPtr<Element> responder;
    for (usize i = 0; i < path.Size() && active(); ++i) {
        if (!IsFocusablePath(path[i].Get())) {
            continue;
        }

        over = path[i]->OnDragOver(event);
        if (over != DragOverReply::Unhandled) {
            responder = path[i];
            break;
        }
    }

    if (!active()) {
        return;
    }

    DragState& updated = drags_[FindDrag(source, user, pointer)];
    const SharedPtr<Element> previous = updated.overTarget.Lock();
    const DragOverReply previousOver = updated.over;
    updated.over = over;
    updated.overTarget = responder ? WeakPtr<Element>(responder) : WeakPtr<Element>{};
    // 응답 대상·응답이 바뀌었으면 옛 대상과 새 대상의 표시를 같은 갱신에서 다시 판정한다(한
    // 순간 둘 다 활성이거나 둘 다 꺼지지 않게 — 36.2.1-4). 같은 대상 안 반복 이동은 그대로다.
    if (previous != responder || previousOver != over) {
        EvaluateDragCandidateAt(previous.Get());
        if (responder.Get() != previous.Get()) {
            EvaluateDragCandidateAt(responder.Get());
        }
    }
}

Result<bool> Application::RouteDragPointer(const PointerEvent& event) noexcept {
    usize index = FindDrag(event.source, event.userId, event.pointerId);
    if (index == drags_.Size()) {
        return Result<bool>::Success(false);
    }

    if (event.type == PointerEventType::Cancel) {
        EndDrag(index, DragEndReason::Cancelled, nullptr, true);
        return Result<bool>::Success(true);
    }

    // 끌기를 시작한 버튼의 놓음이다(다른 버튼은 IsDragPointerEvent가 평소 라우팅으로 보낸다).
    const uint64 id = drags_[index].id;
    UpdateDragPath(event.source, event.userId, event.pointerId, event.position);
    if (!IsActiveDrag(event.source, event.userId, event.pointerId, id)) {
        return Result<bool>::Success(true);
    }

    index = FindDrag(event.source, event.userId, event.pointerId);
    if (event.type == PointerEventType::Up) {
        EndDrag(index, DragEndReason::NotHandled, &event, true);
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

DragEndReason Application::EndDrag(usize index, DragEndReason reason, const PointerEvent* event,
                                   bool restoreHover) noexcept {
    // 상태를 먼저 비운다(UE 5616–5619행 — 콜백 안의 CancelDrag·새 끌기가 두 번 끝내지 않는다).
    DragState drag = Move(drags_[index]);
    (void)drags_.TryRemoveAt(index);
    RefreshDragCandidates();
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
        // 안쪽부터 OnDrop을 bubble한다. 콜백이 떼어 낸 요소는 건너뛰고, 콜백이 새 끌기(내부면 이
        // 사용자의 끌기, 외부면 새 외부 끌기)를 시작하면 남은 bubble을 멈춘다(29.3절).
        const auto restarted = [&]() noexcept {
            return drag.external ? IsExternalDragging() : IsDragging(drag.user);
        };
        bool handled = false;
        for (usize i = 0; i < path.Size() && !handled && !restarted(); ++i) {
            if (IsFocusablePath(path[i].Get())) {
                handled = path[i]->OnDrop(dragEvent);
            }
        }

        ended = handled ? DragEndReason::Dropped : DragEndReason::NotHandled;
    }

    // 놓기·취소 모두 경로 Leave(안쪽부터) → OnDropped다(29.1절). 숨거나 떨어진 요소도 살아 있으면
    // Leave를 받는다(강조를 지울 자리 — 36.10절).
    for (const auto& item : path) {
        item->OnDragLeave(dragEvent);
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

    // 끝난 위치에서 hover를 다시 구한다(다음 이동을 기다리지 않게). 루트 감싸기를 막 풀어 hit
    // grid가 없으면 직접 지정한 Geometry로 찾는다(라우팅과 같은 규칙).
    const SharedPtr<Element> root = DragRoot(drag);
    if (restoreHover && !drag.external && drag.source == PointerSource::Mouse && root &&
        !IsDragging(drag.user)) {
        SharedPtr<Element> recorded;
        Element* hit = nullptr;
        if (hitGrid_.HasSnapshot()) {
            recorded = hitGrid_.Find(pointer.position, *root);
            hit = recorded.Get();
        } else {
            hit = root->HitTest(pointer.position);
        }

        if (auto hovered = UpdateHover(drag.user, hit, root); !hovered) {
            Log::Warning(LogDragDrop, "Hover could not be restored after a drag: {Error}",
                         ErrorCodeName(hovered.Error()));
        }
    }

    return ended;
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
        // 입력 종류별 취소(포인터 취소)는 외부 끌기를 건드리지 않는다 — OS가 그 세션을 끝낸다.
        while (index < drags_.Size() && source &&
               (drags_[index].source != *source || drags_[index].external)) {
            ++index;
        }

        if (index == drags_.Size()) {
            return;
        }

        EndDrag(index, DragEndReason::Cancelled, nullptr, false);
    }
}

void Application::RefreshDragOver(uint32 user) noexcept {
    usize index = FindUserDrag(user);
    if (index == drags_.Size()) {
        return;
    }

    // 지금 위치로 Over를 다시 구하고, 연산에도 알린다(Ctrl 복사 전환이 놓을 곳 밖에서도 바로
    // 보이게 — 29.3절).
    const PointerSource source = drags_[index].source;
    const uint32 pointer = drags_[index].pointer;
    const uint64 id = drags_[index].id;
    UpdateDragPath(source, user, pointer, drags_[index].position);
    if (!IsActiveDrag(source, user, pointer, id)) {
        return;
    }

    index = FindDrag(source, user, pointer);
    const DragState& drag = drags_[index];
    const PointerEvent moved{
        PointerEventType::Move, drag.position, pointer, user, source, drag.button};
    const SharedPtr<DragOperation> operation = drag.operation;
    operation->OnDragged(MakeDragEvent(drag, moved));
}

void Application::AdvanceDrags() noexcept {
    // 장식 층이 트리에서 떨어졌거나(호스트가 닫음) scope가 사라졌으면 끌기를 취소한다(29.4절).
    for (usize remaining = drags_.Size(); remaining > 0; --remaining) {
        usize index = 0;
        bool layerLost = false;
        for (; index < drags_.Size(); ++index) {
            const DragState& drag = drags_[index];
            layerLost = drag.layer && (!root_ || !drag.layer->IsWithin(*root_));
            if (layerLost || !DragRoot(drag)) {
                break;
            }
        }

        if (index == drags_.Size()) {
            return;
        }

        if (layerLost) {
            Log::Warning(LogDragDrop,
                         "The drag decorator of user {User} was closed; the drag is cancelled",
                         drags_[index].user);
            drags_[index].layer.Reset();
        } else {
            Log::Warning(LogDragDrop,
                         "The scope of the drag of user {User} left the tree; the drag is "
                         "cancelled",
                         drags_[index].user);
        }

        EndDrag(index, DragEndReason::Cancelled, nullptr, true);
    }
}

Result<void> Application::AttachDragDecorator(PointerSource source, uint32 user,
                                              uint32 pointer) noexcept {
    usize index = FindDrag(source, user, pointer);
    if (index == drags_.Size() || !root_) {
        return Result<void>::Success();
    }

    const uint64 id = drags_[index].id;
    const SharedPtr<DragOperation> operation = drags_[index].operation;
    auto made = operation->MakeDecorator(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (!made.Value() || !IsActiveDrag(source, user, pointer, id) || !root_) {
        return Result<void>::Success();
    }

    index = FindDrag(source, user, pointer);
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
    const PopupRequest popup{layer.Value(), root_, [](Element&) noexcept {}, true, false, false};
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

usize Application::FindExternalDrag() const noexcept {
    for (usize i = 0; i < drags_.Size(); ++i) {
        if (drags_[i].external) {
            return i;
        }
    }

    return drags_.Size();
}

bool Application::IsExternalDragging() const noexcept {
    return FindExternalDrag() < drags_.Size();
}

bool Application::ExternalDragAccepted(uint64 id) const noexcept {
    const usize index = FindExternalDrag();
    return index < drags_.Size() && drags_[index].id == id &&
           drags_[index].over == DragOverReply::Accept;
}

Result<bool> Application::BeginExternalDrag(SharedPtr<DragOperation> operation,
                                            Vec2 position) noexcept {
    if (!operation) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (const usize stale = FindExternalDrag(); stale < drags_.Size()) {
        Log::Warning(LogDragDrop, "An external drag began before the previous one ended; the "
                                  "previous one is cancelled");
        (void)EndDrag(stale, DragEndReason::Cancelled, nullptr, false);
    }

    auto reserved = drags_.TryEnsureCapacity(drags_.Size() + 1);
    if (!reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    const uint64 id = nextDragId_++;
    (void)drags_.TryPushBack({PointerSource::Mouse,
                              0,
                              ExternalDragPointerId,
                              input::MouseButton::Left,
                              Move(operation),
                              Array<WeakPtr<Element>>(allocator_),
                              {},
                              position,
                              DragOverReply::Unhandled,
                              id,
                              {},
                              false,
                              {},
                              true});
    RefreshDragCandidates();
    UpdateDragPath(PointerSource::Mouse, 0, ExternalDragPointerId, position);
    return Result<bool>::Success(ExternalDragAccepted(id));
}

bool Application::UpdateExternalDrag(Vec2 position) noexcept {
    const usize index = FindExternalDrag();
    if (index == drags_.Size()) {
        return false;
    }

    const uint64 id = drags_[index].id;
    UpdateDragPath(PointerSource::Mouse, 0, ExternalDragPointerId, position);
    return ExternalDragAccepted(id);
}

void Application::LeaveExternalDrag() noexcept {
    if (const usize index = FindExternalDrag(); index < drags_.Size()) {
        (void)EndDrag(index, DragEndReason::Cancelled, nullptr, false);
    }
}

bool Application::DropExternalDrag(Vec2 position) noexcept {
    usize index = FindExternalDrag();
    if (index == drags_.Size()) {
        return false;
    }

    // 놓는 위치로 경로를 다시 구한 뒤(드롭 직전 재판정 — 36.3) OnDrop을 bubble한다.
    const uint64 id = drags_[index].id;
    UpdateDragPath(PointerSource::Mouse, 0, ExternalDragPointerId, position);
    index = FindExternalDrag();
    if (index == drags_.Size() || drags_[index].id != id) {
        return false;
    }

    const PointerEvent dropped{PointerEventType::Up,  position,
                               ExternalDragPointerId, 0,
                               PointerSource::Mouse,  input::MouseButton::Left};
    return EndDrag(index, DragEndReason::NotHandled, &dropped, false) == DragEndReason::Dropped;
}

} // namespace rocks::ui
