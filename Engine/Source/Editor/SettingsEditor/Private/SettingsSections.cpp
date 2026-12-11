#include <SettingsEditor/SettingsSections.h>

namespace rocks::editor {

SettingsSections::SettingsSections(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> SettingsSections::Register(const SettingsSectionDesc& desc,
                                        StringView owner) noexcept {
    if (desc.type == TypeId{} || owner.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(desc.type) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Entry entry{.type = desc.type,
                .owner = String(allocator_),
                .category = String(allocator_),
                .displayName = String(allocator_),
                .description = String(allocator_)};
    auto copied = entry.owner.TryAssign(owner);
    if (copied) {
        copied = entry.category.TryAssign(desc.category);
    }

    if (copied) {
        copied = entry.displayName.TryAssign(desc.displayName);
    }

    if (copied) {
        copied = entry.description.TryAssign(desc.description);
    }

    if (!copied) {
        return copied;
    }

    return entries_.TryPushBack(Move(entry));
}

usize SettingsSections::UnregisterOwner(StringView owner) noexcept {
    usize removed = 0;
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1].owner.View() == owner) {
            (void)entries_.TryRemoveAt(index - 1);
            ++removed;
        }
    }

    return removed;
}

const SettingsSections::Entry* SettingsSections::Find(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
