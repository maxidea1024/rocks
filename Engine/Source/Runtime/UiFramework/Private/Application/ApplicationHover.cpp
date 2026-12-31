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

        for (const HoverItem& item : entry.path) {
            if (item.element.Lock().Get() == &target) {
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

SharedPtr<Element> Application::HoveredElement(uint32 user) const noexcept {
    for (const Hover& entry : hover_) {
        if (entry.user != user || entry.source != PointerSource::Mouse) {
            continue;
        }

        // 경로는 안쪽부터다. 사라진 요소는 건너뛴다.
        for (const HoverItem& item : entry.path) {
            SharedPtr<Element> element = item.element.Lock();
            if (element && root_ && element->IsInputPathActive(*root_, true)) {
                return element;
            }
        }
    }

    return {};
}

void Application::LeaveHoverItem(const HoverItem& item, uint32 user) noexcept {
    const SharedPtr<Element> element = item.element.Lock();
    if (!element || !item.entered) {
        return;
    }

    bool held = false;
    for (Hover& entry : hover_) {
        if (entry.user != user) {
            continue;
        }

        for (HoverItem& other : entry.path) {
            if (other.element.Lock() == element) {
                other.entered = true;
                held = true;
            }
        }
    }

    if (!held) {
        NotifyHoverChanged(*element, user, false);
    }
}

void Application::ReleaseHover(usize index) noexcept {
    const Hover gone = Move(hover_[index]);
    (void)hover_.TryRemoveAt(index);
    ++hoverVersion_;
    for (const HoverItem& item : gone.path) {
        LeaveHoverItem(item, gone.user);
    }
}

void Application::ReleaseTouchHover() noexcept {
    for (usize i = 0; i < hover_.Size();) {
        if (hover_[i].source == PointerSource::Touch) {
            ReleaseHover(i);
            i = 0;
        } else {
            ++i;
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
        bool found = false;
        HoverItem gone;
        uint32 user = 0;
        for (Hover& entry : hover_) {
            for (usize i = 0; i < entry.path.Size() && !found; ++i) {
                const SharedPtr<Element> node = entry.path[i].element.Lock();
                if (node && node->IsWithin(subtree)) {
                    gone = entry.path[i];
                    user = entry.user;
                    found = true;
                    (void)entry.path.TryRemoveAt(i);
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
        for (PointerMemory& memory : pointerMemory_) {
            if (memory.user == user) {
                memory.stale = true;
            }
        }

        LeaveHoverItem(gone, user);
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
        while (n < path.Size() && node && path[n].element.Lock().Get() == node) {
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

    Array<HoverItem> next(allocator_);
    auto reserved = next.TryReserve(path.Size());
    if (!reserved) {
        return reserved;
    }

    for (const auto& item : path) {
        (void)next.TryPushBack(HoverItem{WeakPtr<Element>(item)});
    }

    if (index == hover_.Size()) {
        auto added =
            hover_.TryPushBack(Hover{source, user, pointerId, Array<HoverItem>(allocator_)});
        if (!added) {
            return added;
        }
    }

    // 두 경로의 끝(루트 쪽)이 같은 만큼은 통지 기록을 이어받고 알리지 않는다.
    const Array<HoverItem> previous = Move(hover_[index].path);
    usize exits = previous.Size(), enters = path.Size();
    while (exits && enters && previous[exits - 1].element.Lock() == path[enters - 1]) {
        --exits;
        --enters;
        next[enters].entered = previous[exits].entered;
    }

    hover_[index].path = Move(next);
    ++hoverVersion_;

    // 나감을 먼저, 둘 다 잎에서 루트 쪽으로 보낸다(UE SlateApplication.cpp 5752행 나감, 5910행
    // 들어옴 FBubblePolicy — Docs/Design/UiToolkit 47.6절). 통지가 이 상태를 다시 바꿀 수 있다.
    // 나감은 이미 경로에서 빠졌으므로 끝까지 보내고, 들어옴은 아직 이 포인터의 경로에 있고 들어옴을
    // 받지 않은 요소에만 보낸다.
    for (usize i = 0; i < exits; ++i) {
        LeaveHoverItem(previous[i], user);
    }

    for (usize i = 0; i < enters; ++i) {
        const SharedPtr<Element>& element = path[i];
        HoverItem* own = nullptr;
        bool notified = false;
        for (Hover& entry : hover_) {
            for (HoverItem& item : entry.path) {
                if (entry.user != user || item.element.Lock() != element) {
                    continue;
                }

                notified = notified || item.entered;
                if (entry.Is(source, user, pointerId)) {
                    own = &item;
                }
            }
        }

        if (!own || !root_ || !element->IsInputPathActive(*root_, true)) {
            continue;
        }

        own->entered = true;
        if (!notified) {
            NotifyHoverChanged(*element, user, true);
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
            leaf = entry.path[i].element.Lock();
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
