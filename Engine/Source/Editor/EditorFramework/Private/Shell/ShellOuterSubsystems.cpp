#include "ShellOuterSubsystems.h"

namespace rocks::editor {

namespace {

// 표를 context로 받는 조회 함수다(OuterSubsystemLookup::find).
void* FindShellOuterSubsystem(const void* context, SubsystemKey key) noexcept {
    return static_cast<const ShellOuterSubsystems*>(context)->Find(key);
}

} // namespace

ShellOuterSubsystems::ShellOuterSubsystems(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> ShellOuterSubsystems::Add(SubsystemKey key, void* subsystem) noexcept {
    if (key == nullptr || subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(key) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return entries_.TryPushBack(Entry{key, subsystem});
}

void ShellOuterSubsystems::Remove(SubsystemKey key) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].key == key) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

void* ShellOuterSubsystems::Find(SubsystemKey key) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.key == key) {
            return entry.subsystem;
        }
    }

    return nullptr;
}

OuterSubsystemLookup ShellOuterSubsystems::Lookup() const noexcept {
    return OuterSubsystemLookup{&FindShellOuterSubsystem, this};
}

} // namespace rocks::editor
