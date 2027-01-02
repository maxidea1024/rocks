#include "IkRigTreeNumbers.h"

#include "../IkRigItemFollow.h"
#include "../IkRigSnapshot.h"

namespace rocks::editor {

void IkRigTreeNumbers::Follow(const IkRigSnapshot& snapshot) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (!FollowIkRigItem(entries_[index - 1].item, goals_.View(), snapshot)) {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }

    // 적지 못하면 다음에 이름을 바꾼 목표가 새 번호를 받을 뿐이다.
    goals_.Clear();
    if (!goals_.TryAppend(snapshot.goals.View())) {
        goals_.Clear();
    }
}

Result<uint32> IkRigTreeNumbers::Take(const IkRigItem& item) noexcept {
    if (const uint32 known = Find(item); known != 0) {
        return Result<uint32>::Success(known);
    }

    const auto added = entries_.TryPushBack(Entry{.item = item, .number = last_ + 1});
    return added ? Result<uint32>::Success(++last_) : Result<uint32>::Failure(added.Error());
}

uint32 IkRigTreeNumbers::Find(const IkRigItem& item) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.item == item) {
            return entry.number;
        }
    }

    return 0;
}

const IkRigItem* IkRigTreeNumbers::ItemOf(uint32 number) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.number == number) {
            return &entry.item;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
