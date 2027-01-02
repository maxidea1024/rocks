#include <SkeletonView/SkeletonTreeKeys.h>

#include <SkeletonView/SkeletonModel.h>

namespace rocks::editor {

namespace skeleton_tree_keys_file {

namespace {

// 겹친 이름의 키에 항목 번호를 싣는 자리다. 이름 번호와 종류는 이 아래에 든다.
constexpr uint32 RepeatShift = 40;

} // namespace

} // namespace skeleton_tree_keys_file

using namespace skeleton_tree_keys_file;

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
        // 더한 행은 이름이 없고 번호가 이미 저마다 다르다.
        uint32 serial = ref.number;
        if (ref.kind != SkeletonItemKind::Extra) {
            const uint32 next = static_cast<uint32>(serials_.Count()) + 1;
            const auto found = serials_.FindOrAdd(ref.name, next);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            serial = *found.Value().value;
        }

        uint64 key =
            static_cast<uint64>(serial) * SkeletonItemKindCount + static_cast<uint64>(ref.kind);
        // 같은 키가 둘이면 목록이 행을 만들지 못한다. 망가진 에셋의 겹친 이름은 번호로 가른다.
        if (items_.Find(key) != nullptr) {
            key |= (static_cast<uint64>(item) + 1) << RepeatShift;
        }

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
