#include "CollisionViewState.h"

namespace rocks::editor {

bool CollisionViewState::IsSelected(const CollisionShapeRef& shape) const noexcept {
    for (const CollisionShapeRef& selected : selected_) {
        if (selected == shape) {
            return true;
        }
    }

    return false;
}

void CollisionViewState::Select(Array<CollisionShapeRef>&& shapes) noexcept {
    if (shapes.IsEmpty() && selected_.IsEmpty()) {
        return;
    }

    selected_ = Move(shapes);
    shown_ = shown_ || !selected_.IsEmpty();
    Notify();
}

Result<void> CollisionViewState::Add(const CollisionShapeRef& shape) noexcept {
    // 자리를 먼저 잡으므로 실패하면 그대로다.
    if (auto reserved = selected_.TryReserve(selected_.Size() + 1); !reserved) {
        return reserved;
    }

    for (usize index = selected_.Size(); index > 0; --index) {
        if (selected_[index - 1] == shape) {
            (void)selected_.TryRemoveAt(index - 1);
        }
    }

    (void)selected_.TryPushBack(shape);
    shown_ = true;
    Notify();
    return Result<void>::Success();
}

void CollisionViewState::Remove(const CollisionShapeRef& shape) noexcept {
    const usize before = selected_.Size();
    for (usize index = before; index > 0; --index) {
        if (selected_[index - 1] == shape) {
            (void)selected_.TryRemoveAt(index - 1);
        }
    }

    if (selected_.Size() != before) {
        Notify();
    }
}

void CollisionViewState::Clear() noexcept {
    if (!selected_.IsEmpty()) {
        selected_.Clear();
        Notify();
    }
}

void CollisionViewState::SetShown(bool shown) noexcept {
    if (shown_ == shown) {
        return;
    }

    shown_ = shown;
    if (!shown) {
        selected_.Clear();
    }

    Notify();
}

void CollisionViewState::KeepExisting(const SimpleCollision& collision) noexcept {
    const usize before = selected_.Size();
    for (usize index = before; index > 0; --index) {
        if (!HasCollisionShape(collision, selected_[index - 1])) {
            (void)selected_.TryRemoveAt(index - 1);
        }
    }

    if (selected_.Size() != before) {
        Notify();
    }
}

void CollisionViewState::Notify() noexcept {
    if (changed_.IsBound()) {
        changed_.Execute();
    }
}

} // namespace rocks::editor
