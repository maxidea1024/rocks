#include "SkeletonVirtualBones.h"

#include <Base/InitializerList.h>

namespace rocks::editor {

const VirtualBone* FindVirtualBone(Span<const VirtualBone> bones, Name name) noexcept {
    for (const VirtualBone& bone : bones) {
        if (bone.name == name) {
            return &bone;
        }
    }

    return nullptr;
}

bool HasVirtualBone(Span<const VirtualBone> bones, Name source, Name target) noexcept {
    for (const VirtualBone& bone : bones) {
        if (bone.sourceBone == source && bone.targetBone == target) {
            return true;
        }
    }

    return false;
}

bool HasRepeatedVirtualBone(Span<const VirtualBone> bones) noexcept {
    for (usize index = 0; index < bones.Size(); ++index) {
        if (HasVirtualBone(bones.Slice(0, index), bones[index].sourceBone,
                           bones[index].targetBone)) {
            return true;
        }
    }

    return false;
}

void RenameVirtualBone(Span<VirtualBone> bones, Name from, Name to) noexcept {
    for (VirtualBone& bone : bones) {
        for (Name* const name : {&bone.name, &bone.sourceBone, &bone.targetBone}) {
            if (*name == from) {
                *name = to;
            }
        }
    }
}

Optional<VirtualBone> RemoveVirtualBone(Array<VirtualBone>& bones, Name name) noexcept {
    const VirtualBone* const found = FindVirtualBone(bones.View(), name);
    if (found == nullptr) {
        return {};
    }

    const VirtualBone removed = *found;
    (void)bones.TryRemoveAt(static_cast<usize>(found - bones.Data()));
    for (VirtualBone& bone : bones) {
        if (bone.sourceBone == name) {
            bone.sourceBone = removed.sourceBone;
        }

        if (bone.targetBone == name) {
            bone.targetBone = removed.targetBone;
        }
    }

    return removed;
}

VirtualBoneNameParts SplitVirtualBoneName(StringView name) noexcept {
    const usize prefix = VirtualBonePrefix.ByteCount();
    if (name.ByteCount() <= prefix || !name.StartsWith(VirtualBonePrefix)) {
        return {.prefix = {}, .rest = name};
    }

    return {.prefix = name.SliceBytes(0, prefix).TrimAscii(),
            .rest = name.SliceBytes(prefix, name.ByteCount() - prefix)};
}

} // namespace rocks::editor
