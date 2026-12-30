#include "TypefaceNameTable.h"

#include <Core/Text/Name.h>

namespace rocks::ui::detail {

TypefaceNameTable::TypefaceNameTable(Allocator& allocator, uint32 maxNames) noexcept
    : allocator_(allocator), maxNames_(maxNames < MaxNames ? maxNames : MaxNames),
      names_(allocator) {
}

Result<Typeface> TypefaceNameTable::FindOrAdd(StringView name) noexcept {
    using Found = Result<Typeface>;
    if (!name.ValidateUtf8()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    if (NameTextEquals(name, StringView())) {
        return Found::Success(Typeface::First);
    }

    for (uint32 value = 0; value < static_cast<uint32>(Typeface::First); ++value) {
        const auto typeface = static_cast<Typeface>(value);
        if (NameTextEquals(TypefaceName(typeface), name)) {
            return Found::Success(typeface);
        }
    }

    platform::LockGuard lock(mutex_);
    for (usize index = 0; index < names_.Size(); ++index) {
        if (NameTextEquals(names_[index]->View(), name)) {
            return Found::Success(static_cast<Typeface>(FirstNumber + index));
        }
    }

    if (names_.Size() >= maxNames_) {
        return Found::Failure(ErrorCode::CapacityExceeded);
    }

    auto copy = UniquePtr<String>::TryMake(allocator_, allocator_);
    if (!copy) {
        return Found::Failure(copy.Error());
    }

    if (auto assigned = copy.Value()->TryAssign(name); !assigned) {
        return Found::Failure(assigned.Error());
    }

    const auto added = static_cast<Typeface>(FirstNumber + names_.Size());
    if (auto pushed = names_.TryPushBack(Move(copy.Value())); !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(added);
}

StringView TypefaceNameTable::Find(Typeface typeface, bool& found) const noexcept {
    const auto number = static_cast<uint32>(typeface);
    found = false;
    if (number < FirstNumber) {
        return StringView();
    }

    platform::LockGuard lock(mutex_);
    const usize index = number - FirstNumber;
    if (index >= names_.Size()) {
        return StringView();
    }

    found = true;
    return names_[index]->View();
}

} // namespace rocks::ui::detail
