#include <Inspector/InspectorViewState.h>

namespace rocks::editor {

InspectorViewState::InspectorViewState(Allocator& allocator) noexcept
    : allocator_(allocator), expansions_(allocator) {
}

Optional<bool> InspectorViewState::Expansion(StringView key) const noexcept {
    const bool* found = expansions_.Find(key);
    if (found == nullptr) {
        return {};
    }

    return *found;
}

Result<void> InspectorViewState::SetExpansion(StringView key, bool expanded) noexcept {
    if (key.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bool* found = expansions_.Find(key); found != nullptr) {
        *found = expanded;
        return Result<void>::Success();
    }

    String owned(allocator_);
    if (auto assigned = owned.TryAssign(key); !assigned) {
        return assigned;
    }

    auto inserted = expansions_.Insert(Move(owned), expanded);
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
