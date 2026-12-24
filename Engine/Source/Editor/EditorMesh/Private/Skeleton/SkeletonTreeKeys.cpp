#include "SkeletonTreeKeys.h"

#include "SkeletonModel.h"

namespace rocks::editor {

Result<void> SkeletonTreeKeys::Assign(const SkeletonModel& model) noexcept {
    keys_.Clear();
    items_.Clear();
    auto assigned = AssignAll(model);
    if (!assigned) {
        keys_.Clear();
        items_.Clear();
    }

    return assigned;
}

Result<void> SkeletonTreeKeys::AssignAll(const SkeletonModel& model) noexcept {
    const uint32 count = static_cast<uint32>(model.Items().Size());
    if (auto reserved = keys_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = items_.Reserve(count); !reserved) {
        return reserved;
    }

    for (uint32 item = 0; item < count; ++item) {
        const SkeletonItemRef& ref = model.Items()[item].ref;
        const uint32 next = static_cast<uint32>(serials_.Count()) + 1;
        const auto serial = serials_.FindOrAdd(ref.name, next);
        if (!serial) {
            return Result<void>::Failure(serial.Error());
        }

        const uint64 key = static_cast<uint64>(*serial.Value().value) * SkeletonItemKindCount +
                           static_cast<uint64>(ref.kind);
        if (auto added = keys_.TryPushBack(key); !added) {
            return added;
        }

        if (auto mapped = items_.InsertOrAssign(key, item); !mapped) {
            return Result<void>::Failure(mapped.Error());
        }
    }

    return Result<void>::Success();
}

uint32 SkeletonTreeKeys::ItemOf(uint64 key) const noexcept {
    const uint32* found = items_.Find(key);
    return found != nullptr ? *found : NoSkeletonItem;
}

} // namespace rocks::editor
