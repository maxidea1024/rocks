#include <Inspector/InspectorViewState.h>

namespace rocks::editor {

InspectorViewState::InspectorViewState(Allocator& allocator) noexcept
    : allocator_(allocator), expansions_(allocator), sections_(allocator) {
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

Span<const String> InspectorViewState::Sections(StringView type) const noexcept {
    const Array<String>* found = sections_.Find(type);
    return found != nullptr ? found->View() : Span<const String>();
}

Result<void> InspectorViewState::SetSections(StringView type,
                                             Span<const String> sections) noexcept {
    if (type.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> copy(allocator_);
    for (const String& section : sections) {
        String name(allocator_);
        auto stored = name.TryAssign(section.View());
        if (stored) {
            stored = copy.TryPushBack(Move(name));
        }

        if (!stored) {
            return stored;
        }
    }

    if (Array<String>* found = sections_.Find(type); found != nullptr) {
        *found = Move(copy);
        return Result<void>::Success();
    }

    String owned(allocator_);
    if (auto assigned = owned.TryAssign(type); !assigned) {
        return assigned;
    }

    auto inserted = sections_.Insert(Move(owned), Move(copy));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

} // namespace rocks::editor
