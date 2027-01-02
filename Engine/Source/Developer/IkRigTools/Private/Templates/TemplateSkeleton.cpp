#include "TemplateSkeleton.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkHierarchy.h>

namespace rocks {

TemplateSkeleton::TemplateSkeleton(Allocator& allocator) noexcept
    : text_(allocator), bones_(allocator) {
}

Result<void> TemplateSkeleton::Fill(const IkHierarchy& hierarchy, NamePool& names) noexcept {
    text_.Clear();
    bones_.Clear();
    Result<void> read = ReadNames(hierarchy, names);
    if (!read) {
        text_.Clear();
        bones_.Clear();
        return read;
    }

    RemoveCommonPrefix();
    return read;
}

Result<void> TemplateSkeleton::ReadNames(const IkHierarchy& hierarchy, NamePool& names) noexcept {
    for (uint32 bone = 0; bone < hierarchy.BoneCount() && !hierarchy.IsVirtual(bone); ++bone) {
        auto name = names.Acquire(hierarchy.BoneName(bone));
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const StringView text = name.Value().View();
        const Bone added{.begin = static_cast<uint32>(text_.ByteCount()),
                         .bytes = static_cast<uint32>(text.ByteCount()),
                         .parent = hierarchy.ParentIndex(bone)};
        if (auto appended = text_.TryAppend(text); !appended) {
            return appended;
        }

        if (auto pushed = bones_.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void TemplateSkeleton::RemoveCommonPrefix() noexcept {
    if (bones_.Size() < 2) {
        // 본이 하나면 이름 모두가 앞부분이 된다.
        return;
    }

    const StringView first = BoneName(0);
    usize common = first.ByteCount();
    usize shortest = common;
    for (uint32 bone = 1; bone < BoneCount(); ++bone) {
        const StringView name = BoneName(bone);
        shortest = math::Min(shortest, name.ByteCount());
        common = math::Min(common, name.ByteCount());
        usize same = 0;
        while (same < common && name.Data()[same] == first.Data()[same]) {
            ++same;
        }

        common = same;
    }

    if (common == shortest) {
        // 이름 하나가 통째로 앞부분이다("spine"과 "spine_01"). 붙인 앞부분이 아니다.
        return;
    }

    for (Bone& bone : bones_) {
        bone.begin += static_cast<uint32>(common);
        bone.bytes -= static_cast<uint32>(common);
    }
}

StringView TemplateSkeleton::BoneName(uint32 bone) const noexcept {
    return StringView(text_.View().Data() + bones_[bone].begin, bones_[bone].bytes);
}

int32 TemplateSkeleton::Find(StringView name) const noexcept {
    for (uint32 bone = 0; bone < BoneCount(); ++bone) {
        if (bones_[bone].bytes == name.ByteCount() &&
            EqualsIgnoringAsciiCase(BoneName(bone), name)) {
            return static_cast<int32>(bone);
        }
    }

    return -1;
}

bool TemplateSkeleton::IsAncestorOrSelf(uint32 ancestor, uint32 bone) const noexcept {
    // 부모는 늘 앞에 있다.
    int32 above = static_cast<int32>(bone);
    while (above > static_cast<int32>(ancestor)) {
        above = bones_[static_cast<usize>(above)].parent;
    }

    return above == static_cast<int32>(ancestor);
}

} // namespace rocks
