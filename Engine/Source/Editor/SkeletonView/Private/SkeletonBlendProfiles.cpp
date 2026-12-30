#include <SkeletonView/SkeletonBlendProfiles.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NameText.h>

namespace rocks::editor {

namespace skeleton_blend_profiles_file {

namespace {

constexpr float DefaultScale = 1.0f;

bool IsSameProfile(const BoneBlendProfile& left, const BoneBlendProfile& right) noexcept {
    bool same = IsSameNameText(left.name, right.name) && left.mode == right.mode &&
                left.bones.Size() == right.bones.Size();
    for (usize index = 0; same && index < left.bones.Size(); ++index) {
        same = IsSameNameText(left.bones[index].boneName, right.bones[index].boneName) &&
               left.bones[index].scale == right.bones[index].scale;
    }

    return same;
}

} // namespace

} // namespace skeleton_blend_profiles_file

using namespace skeleton_blend_profiles_file;

const BoneBlendProfile* FindBlendProfile(Span<const BoneBlendProfile> profiles,
                                         Name name) noexcept {
    for (const BoneBlendProfile& profile : profiles) {
        if (profile.name == name) {
            return &profile;
        }
    }

    return nullptr;
}

float BlendScaleOf(const BoneBlendProfile& profile, Name bone) noexcept {
    for (const BoneBlendScale& entry : profile.bones) {
        if (entry.boneName == bone) {
            return entry.scale;
        }
    }

    return DefaultScale;
}

bool AreSameBlendProfiles(Span<const BoneBlendProfile> left,
                          Span<const BoneBlendProfile> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = IsSameProfile(left[index], right[index]);
    }

    return same;
}

Result<void> CopyBlendProfiles(Span<const BoneBlendProfile> from,
                               Array<BoneBlendProfile>& to) noexcept {
    to.Clear();
    if (auto reserved = to.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    for (const BoneBlendProfile& profile : from) {
        BoneBlendProfile copy(to.GetAllocator());
        copy.name = profile.name;
        copy.mode = profile.mode;
        auto copied = copy.bones.TryAppend(profile.bones.View());
        if (copied) {
            copied = to.TryPushBack(Move(copy));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

void SkeletonBlendProfiles::Clear() noexcept {
    names_.Clear();
    parents_.Clear();
    profiles_.Clear();
    changed_ = false;
}

Result<void> SkeletonBlendProfiles::Read(const Skeleton& skeleton) noexcept {
    Clear();
    const Array<BoneInfo>& bones = skeleton.bones.bones;
    const usize count = bones.Size() + skeleton.virtualBones.Size();
    auto read = names_.TryReserve(count);
    if (read) {
        read = parents_.TryReserve(count);
    }

    const auto add = [this](Name name, int32 parent) noexcept {
        auto added = names_.TryPushBack(name);
        return added ? parents_.TryPushBack(parent) : Move(added);
    };
    for (usize bone = 0; read && bone < bones.Size(); ++bone) {
        read = add(bones[bone].name, bones[bone].parentIndex);
    }

    for (usize bone = 0; read && bone < skeleton.virtualBones.Size(); ++bone) {
        const VirtualBone& entry = skeleton.virtualBones[bone];
        int32 source = NoParentBone;
        for (usize joint = 0; joint < names_.Size(); ++joint) {
            if (names_[joint] == entry.sourceBone) {
                source = static_cast<int32>(joint);
                break;
            }
        }

        read = add(entry.name, source);
    }

    if (read) {
        read = CopyBlendProfiles(skeleton.blendProfiles.View(), profiles_);
    }

    if (!read) {
        Clear();
    }

    return read;
}

usize SkeletonBlendProfiles::IndexOf(Name profile) const noexcept {
    usize index = 0;
    while (index < profiles_.Size() && profiles_[index].name != profile) {
        ++index;
    }

    return index;
}

Result<void> SkeletonBlendProfiles::Create(Name name, BoneBlendProfileMode mode) noexcept {
    if (name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IndexOf(name) != profiles_.Size()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    BoneBlendProfile profile(profiles_.GetAllocator());
    profile.name = name;
    profile.mode = mode;
    auto added = profiles_.TryPushBack(Move(profile));
    changed_ = changed_ || added;
    return added;
}

Result<void> SkeletonBlendProfiles::Rename(Name from, Name to) noexcept {
    const usize index = IndexOf(from);
    if (index == profiles_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (to.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (const usize used = IndexOf(to); used != profiles_.Size() && used != index) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!IsSameNameText(profiles_[index].name, to)) {
        profiles_[index].name = to;
        changed_ = true;
    }

    return Result<void>::Success();
}

Result<void> SkeletonBlendProfiles::Remove(Name name) noexcept {
    const usize index = IndexOf(name);
    if (index == profiles_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto removed = profiles_.TryRemoveAt(index);
    changed_ = changed_ || removed;
    return removed;
}

Result<void> SkeletonBlendProfiles::SetScale(Name profile, Name bone, float scale,
                                             bool descendants) noexcept {
    if (!math::IsFinite(scale) || scale < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize picked = 0;
    while (picked < names_.Size() && names_[picked] != bone) {
        ++picked;
    }

    const usize index = IndexOf(profile);
    if (picked == names_.Size() || index == profiles_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<bool> marked(names_.GetAllocator());
    if (auto sized = marked.TryResize(names_.Size()); !sized) {
        return sized;
    }

    marked[picked] = true;
    // 부모와 소스 본은 늘 앞에 있다.
    for (usize joint = picked + 1; descendants && joint < names_.Size(); ++joint) {
        const int32 parent = parents_[joint];
        marked[joint] =
            parent >= 0 && static_cast<usize>(parent) < joint && marked[static_cast<usize>(parent)];
    }

    // 새 배열을 다 만든 뒤 바꾼다. 있던 것의 차례는 그대로이고, 새로 적는 것은 뒤에 본의 차례로
    // 온다.
    BoneBlendProfile& target = profiles_[index];
    Array<BoneBlendScale> next(target.bones.GetAllocator());
    bool changed = false;
    for (const BoneBlendScale& entry : target.bones) {
        usize joint = 0;
        while (joint < names_.Size() && names_[joint] != entry.boneName) {
            ++joint;
        }

        BoneBlendScale kept = entry;
        if (joint < names_.Size() && marked[joint]) {
            marked[joint] = false;
            changed = changed || entry.scale != scale || scale == DefaultScale;
            kept.scale = scale;
            if (scale == DefaultScale) {
                continue;
            }
        }

        if (auto added = next.TryPushBack(kept); !added) {
            return added;
        }
    }

    for (usize joint = 0; scale != DefaultScale && joint < names_.Size(); ++joint) {
        if (!marked[joint]) {
            continue;
        }

        BoneBlendScale entry;
        entry.boneName = names_[joint];
        entry.scale = scale;
        if (auto added = next.TryPushBack(entry); !added) {
            return added;
        }

        changed = true;
    }

    if (changed) {
        target.bones = Move(next);
        changed_ = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
