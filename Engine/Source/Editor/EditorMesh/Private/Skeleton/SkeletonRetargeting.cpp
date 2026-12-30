#include "SkeletonRetargeting.h"

namespace rocks::editor {

void SkeletonRetargeting::Clear() noexcept {
    names_.Clear();
    parents_.Clear();
    modes_.Clear();
    changed_ = false;
}

Result<void> SkeletonRetargeting::Read(const Skeleton& skeleton) noexcept {
    Clear();
    const Array<BoneInfo>& bones = skeleton.bones.bones;
    auto read = names_.TryReserve(bones.Size());
    if (read) {
        read = parents_.TryReserve(bones.Size());
    }

    for (usize bone = 0; read && bone < bones.Size(); ++bone) {
        read = names_.TryPushBack(bones[bone].name);
        if (read) {
            read = parents_.TryPushBack(bones[bone].parentIndex);
        }
    }

    if (read) {
        read = modes_.TryAppend(skeleton.retargetModes.View());
    }

    if (!read) {
        Clear();
    }

    return read;
}

Result<void> SkeletonRetargeting::Set(Span<const Name> bones, BoneTranslationRetarget mode,
                                      bool descendants) noexcept {
    if (modes_.Size() != names_.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<bool> marked(names_.GetAllocator());
    if (auto sized = marked.TryResize(names_.Size()); !sized) {
        return sized;
    }

    for (const Name name : bones) {
        usize found = 0;
        while (found < names_.Size() && names_[found] != name) {
            ++found;
        }

        if (found == names_.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        marked[found] = true;
    }

    for (usize bone = 0; bone < names_.Size(); ++bone) {
        // 부모는 늘 앞에 있다.
        const int32 parent = parents_[bone];
        if (descendants && parent >= 0 && static_cast<usize>(parent) < bone &&
            marked[static_cast<usize>(parent)]) {
            marked[bone] = true;
        }

        if (marked[bone] && modes_[bone] != mode) {
            modes_[bone] = mode;
            changed_ = true;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
