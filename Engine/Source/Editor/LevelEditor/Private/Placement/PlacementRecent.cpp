#include "PlacementRecent.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>

// 최근 배치 목록이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 15).
namespace rocks::editor {

namespace {

usize FindRecentName(const Array<String>& names, StringView name) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(names[index].View(), name)) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace

PlacementRecent::PlacementRecent(Allocator& allocator) noexcept : names_(allocator) {
}

Result<void> PlacementRecent::Assign(Span<const StringView> names) noexcept {
    names_.Clear();
    // 빼는 이름 수다(빈 이름·겹침·상한 뒤 — 손으로 고친 사용자 파일이 조용히 줄지 않게 알린다).
    usize dropped = 0;
    for (const StringView name : names) {
        if (names_.Size() == PlacementRecentMax || name.IsEmpty() ||
            FindRecentName(names_, name) != IndexNone) {
            ++dropped;
            continue;
        }

        String copy(names_.GetAllocator());
        if (auto copied = copy.TryAssign(name); !copied) {
            names_.Clear();
            return copied;
        }

        if (auto pushed = names_.TryPushBack(Move(copy)); !pushed) {
            names_.Clear();
            return pushed;
        }
    }

    if (dropped != 0) {
        Log::Info(LogLevelEditor,
                  "The recently placed list had {Count} empty, repeated or extra names; they were "
                  "dropped",
                  dropped);
    }

    return Result<void>::Success();
}

Result<void> PlacementRecent::Push(StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 철자로 넣는다(UE AddToRecentlyPlaced는 같은 항목을 지우고 새 항목을 앞에 넣는다). 할당은
    // 목록을 바꾸기 전에 끝낸다(실패하면 목록은 그대로다).
    String fresh(names_.GetAllocator());
    if (auto copied = fresh.TryAssign(name); !copied) {
        return copied;
    }

    const usize found = FindRecentName(names_, name);
    if (found != IndexNone) {
        // 있던 자리에 새 철자를 두고 앞으로 굴린다(할당 없음).
        names_[found] = Move(fresh);
        for (usize at = found; at > 0; --at) {
            String carried = Move(names_[at]);
            names_[at] = Move(names_[at - 1]);
            names_[at - 1] = Move(carried);
        }

        return Result<void>::Success();
    }

    if (auto inserted = names_.TryInsert(Move(fresh), 0); !inserted) {
        return inserted;
    }

    if (names_.Size() > PlacementRecentMax) {
        return names_.TryRemoveAt(PlacementRecentMax, names_.Size() - PlacementRecentMax);
    }

    return Result<void>::Success();
}

Result<void> PlacementRecent::Names(Array<StringView>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(names_.Size()); !reserved) {
        return reserved;
    }

    for (const String& name : names_) {
        (void)out.TryPushBack(name.View());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
