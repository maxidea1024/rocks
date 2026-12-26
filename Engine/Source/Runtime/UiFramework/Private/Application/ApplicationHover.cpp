#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

// 올림이 바뀐 요소에 알리고 그 부모에도 알린다(부모가 행 바탕을 대신 그릴 수 있다 — 53.16.4절).
void NotifyHoverChanged(Element& item, uint32 user, bool entered) noexcept {
    if (entered) {
        item.OnMouseEnter(user);
    } else {
        item.OnMouseLeave(user);
    }

    if (Element* parent = item.Parent()) {
        parent->OnChildHoverChanged(item);
    }
}

} // namespace

bool Application::IsHovered(const Element& target, uint32 user) const noexcept {
    for (const auto& entry : hover_) {
        if (entry.user != user) {
            continue;
        }

        for (const auto& weak : entry.path) {
            if (weak.Lock().Get() == &target) {
                return root_ && target.IsInputPathActive(*root_, true);
            }
        }
    }

    return false;
}

bool Application::IsHoveredByAnyUser(const Element& target) const noexcept {
    for (const auto& entry : hover_) {
        if (IsHovered(target, entry.user)) {
            return true;
        }
    }

    return false;
}

bool Application::IsHeldByOtherPointer(const Element& item, PointerSource source, uint32 user,
                                       uint32 pointerId) const noexcept {
    for (const Hover& entry : hover_) {
        if (entry.user != user || entry.Is(source, user, pointerId)) {
            continue;
        }

        for (const auto& weak : entry.path) {
            if (weak.Lock().Get() == &item) {
                return true;
            }
        }
    }

    return false;
}

void Application::ReleaseHover(usize index) noexcept {
    const Hover gone = Move(hover_[index]);
    (void)hover_.TryRemoveAt(index);
    ++hoverVersion_;
    for (const auto& weak : gone.path) {
        if (auto item = weak.Lock();
            item && !IsHeldByOtherPointer(*item, gone.source, gone.user, gone.pointerId)) {
            NotifyHoverChanged(*item, gone.user, false);
        }
    }
}

void Application::ClearHover(uint32 user) noexcept {
    CloseToolTip(user);
    // 통지가 목록을 바꿀 수 있어 하나를 뺄 때마다 처음부터 다시 찾는다.
    for (usize i = 0; i < hover_.Size();) {
        if (hover_[i].user == user) {
            ReleaseHover(i);
            i = 0;
        } else {
            ++i;
        }
    }
}

void Application::ClearHover(PointerSource source, uint32 user, uint32 pointerId) noexcept {
    if (source == PointerSource::Mouse) {
        CloseToolTip(user);
    }

    for (usize i = 0; i < hover_.Size(); ++i) {
        if (hover_[i].Is(source, user, pointerId)) {
            ReleaseHover(i);
            return;
        }
    }
}

void Application::ReleaseHoverForSubtree(const Element& subtree) noexcept {
    // 알림이 경로를 바꿀 수 있어 하나를 뺄 때마다 처음부터 다시 찾는다.
    for (;;) {
        SharedPtr<Element> found;
        uint32 user = 0;
        PointerSource source = PointerSource::Mouse;
        uint32 pointerId = 0;
        for (Hover& entry : hover_) {
            for (usize i = 0; i < entry.path.Size() && !found; ++i) {
                SharedPtr<Element> node = entry.path[i].Lock();
                if (node && node->IsWithin(subtree)) {
                    (void)entry.path.TryRemoveAt(i);
                    found = Move(node);
                    user = entry.user;
                    source = entry.source;
                    pointerId = entry.pointerId;
                }
            }

            if (found) {
                break;
            }
        }

        if (!found) {
            return;
        }

        ++hoverVersion_;
        // 같은 사용자의 다른 포인터가 남았으면 그 포인터에서 뺄 때 한 번만 알린다.
        if (IsHeldByOtherPointer(*found, source, user, pointerId)) {
            continue;
        }

        for (PointerMemory& memory : pointerMemory_) {
            if (memory.user == user) {
                memory.stale = true;
            }
        }

        NotifyHoverChanged(*found, user, false);
    }
}

Result<void> Application::UpdateHover(PointerSource source, uint32 user, uint32 pointerId,
                                      Element* hit, const SharedPtr<Element>& scope) noexcept {
    usize index = 0;
    while (index < hover_.Size() && !hover_[index].Is(source, user, pointerId)) {
        ++index;
    }

    if (!hit) {
        ClearHover(source, user, pointerId);
        return Result<void>::Success();
    }

    // 안정된 포인터 경로에서는 배열 할당과 사용자 콜백을 생략한다.
    if (index < hover_.Size()) {
        const auto& path = hover_[index].path;
        const Element* node = hit;
        usize n = 0;
        while (n < path.Size() && node && path[n].Lock().Get() == node) {
            ++n;
            if (node == scope.Get()) {
                node = nullptr;
                break;
            }

            node = node->Parent();
        }

        if (!node && n == path.Size()) {
            return Result<void>::Success();
        }
    }

    Array<SharedPtr<Element>> path(allocator_);
    auto built = BuildPath(hit, scope, path);
    if (!built) {
        return built;
    }

    Array<WeakPtr<Element>> next(allocator_);
    auto reserved = next.TryReserve(path.Size());
    if (!reserved) {
        return reserved;
    }

    for (const auto& item : path) {
        (void)next.TryPushBack(WeakPtr<Element>(item));
    }

    if (index == hover_.Size()) {
        auto added =
            hover_.TryPushBack(Hover{source, user, pointerId, Array<WeakPtr<Element>>(allocator_)});
        if (!added) {
            return added;
        }
    }

    auto previous = Move(hover_[index].path);
    hover_[index].path = Move(next);
    const uint64 version = ++hoverVersion_;
    usize exits = previous.Size(), enters = path.Size();
    while (exits && enters && previous[exits - 1].Lock() == path[enters - 1]) {
        --exits;
        --enters;
    }

    // 나감을 먼저, 둘 다 잎에서 루트 쪽으로 보낸다(UE SlateApplication.cpp 5752행 나감, 5910행
    // 들어옴 FBubblePolicy — Docs/Design/UiToolkit 47.6절).
    for (usize i = 0; i < exits && version == hoverVersion_; ++i) {
        if (auto item = previous[i].Lock();
            item && !IsHeldByOtherPointer(*item, source, user, pointerId)) {
            NotifyHoverChanged(*item, user, false);
        }
    }
    for (usize i = 0; i < enters && version == hoverVersion_; ++i) {
        auto& item = path[i];
        if (root_ && item->IsInputPathActive(*root_, true) &&
            !IsHeldByOtherPointer(*item, source, user, pointerId)) {
            NotifyHoverChanged(*item, user, true);
        }
    }

    return Result<void>::Success();
}

Result<void> Application::EnterTouchHover(const PointerEvent& event,
                                          Span<const SharedPtr<Element>> path,
                                          const SharedPtr<Element>& scope) noexcept {
    Element* hovered = nullptr;
    for (const SharedPtr<Element>& item : path) {
        if (root_ && item->IsWithin(*scope) && item->IsInputPathActive(*root_, true)) {
            hovered = item.Get();
            break;
        }
    }

    for (const auto& capture : captures_) {
        if (capture.source != event.source || capture.userId != event.userId ||
            capture.pointerId != event.pointerId) {
            continue;
        }

        const SharedPtr<Element> captor = capture.target.Lock();
        while (captor && hovered && !captor->IsWithin(*hovered)) {
            hovered = hovered->Parent();
        }
    }

    return UpdateHover(event.source, event.userId, event.pointerId, hovered, scope);
}

Result<void> Application::NarrowHoverToCaptor(const PointerEvent& event, const Element& captor,
                                              const SharedPtr<Element>& scope) noexcept {
    for (const auto& entry : hover_) {
        if (!entry.Is(event.source, event.userId, event.pointerId) || entry.path.IsEmpty()) {
            continue;
        }

        // 경로는 잎이 먼저다. 살아 있는 첫 항목부터 captor를 품는 가장 깊은 조상까지 올린다. 누름이
        // hover를 먼저 고치므로 captor는 늘 경로에 있다(UE는 captor가 경로에 없으면 창까지 모두
        // 나감을 보낸다 — Rocks는 그 경우에도 captor와의 공통 조상은 남긴다).
        SharedPtr<Element> leaf;
        for (usize i = 0; i < entry.path.Size() && !leaf; ++i) {
            leaf = entry.path[i].Lock();
        }

        Element* hovered = leaf.Get();
        while (hovered && !captor.IsWithin(*hovered)) {
            hovered = hovered->Parent();
        }

        return UpdateHover(event.source, event.userId, event.pointerId, hovered, scope);
    }

    return Result<void>::Success();
}
} // namespace rocks::ui
