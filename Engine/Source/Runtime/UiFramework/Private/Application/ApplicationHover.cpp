#include <UiFramework/Application/Application.h>

namespace rocks::ui {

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

void Application::ClearHover(uint32 user) noexcept {
    CloseToolTip(user);
    for (usize i = 0; i < hover_.Size(); ++i) {
        if (hover_[i].user != user) {
            continue;
        }

        auto path = Move(hover_[i].path);
        (void)hover_.TryRemoveAt(i);
        ++hoverVersion_;
        for (const auto& weak : path) {
            if (auto item = weak.Lock()) {
                item->OnMouseLeave(user);
            }
        }

        return;
    }
}

Result<void> Application::UpdateHover(uint32 user, Element* hit,
                                      const SharedPtr<Element>& scope) noexcept {
    usize index = 0;
    while (index < hover_.Size() && hover_[index].user != user) {
        ++index;
    }

    if (!hit) {
        ClearHover(user);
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
        auto added = hover_.TryPushBack(Hover{user, Array<WeakPtr<Element>>(allocator_)});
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
        if (auto item = previous[i].Lock()) {
            item->OnMouseLeave(user);
        }
    }
    for (usize i = 0; i < enters && version == hoverVersion_; ++i) {
        auto& item = path[i];
        if (root_ && item->IsInputPathActive(*root_, true)) {
            item->OnMouseEnter(user);
        }
    }

    return Result<void>::Success();
}

Result<void> Application::NarrowHoverToCaptor(uint32 user, const Element& captor,
                                              const SharedPtr<Element>& scope) noexcept {
    for (const auto& entry : hover_) {
        if (entry.user != user || entry.path.IsEmpty()) {
            continue;
        }

        // 경로는 잎이 먼저다. captor를 품는 가장 깊은 조상까지 올린다(captor가 경로에 없으면 경로
        // 전체가 나간다 — UE도 지난 경로를 끝까지 돈다).
        const auto leaf = entry.path[0].Lock();
        Element* hovered = leaf.Get();
        while (hovered && !captor.IsWithin(*hovered)) {
            hovered = hovered->Parent();
        }

        return UpdateHover(user, hovered, scope);
    }

    return Result<void>::Success();
}
} // namespace rocks::ui
