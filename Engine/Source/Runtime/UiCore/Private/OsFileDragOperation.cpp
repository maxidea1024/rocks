#include <UiCore/OsFileDragOperation.h>

namespace rocks::ui {

OsFileDragOperation::OsFileDragOperation(Allocator& allocator) noexcept
    : allocator_(allocator), paths_(allocator) {
}

Result<void> OsFileDragOperation::SetPaths(Span<const String> paths) noexcept {
    paths_.Clear();
    if (auto reserved = paths_.TryReserve(paths.Size()); !reserved) {
        return reserved;
    }

    for (const String& path : paths) {
        String copy(allocator_);
        if (auto assigned = copy.TryAssign(path.View()); !assigned) {
            paths_.Clear();
            return assigned;
        }

        (void)paths_.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

Span<const String> OsFileDragOperation::Paths() const noexcept {
    return paths_.View();
}

} // namespace rocks::ui
