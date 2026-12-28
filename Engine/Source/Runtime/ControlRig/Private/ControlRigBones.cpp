
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Move.h>

namespace rocks {

ControlRigBones::ControlRigBones(Allocator& allocator) noexcept
    : bones_(allocator), component_(allocator), curves_(allocator), indices_(allocator) {
}

Result<SharedPtr<const ControlRigBones>> ControlRigBones::Create(Span<const ControlRigBone> bones,
                                                                 Span<const Name> curves,
                                                                 Allocator& allocator) noexcept {
    using Created = Result<SharedPtr<const ControlRigBones>>;
    auto made = SharedPtr<ControlRigBones>::TryMake(allocator, allocator);
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto filled = made.Value()->Fill(bones, curves); !filled) {
        return Created::Failure(filled.Error());
    }

    return Created::Success(SharedPtr<const ControlRigBones>(Move(made.Value())));
}

Result<void> ControlRigBones::Fill(Span<const ControlRigBone> bones,
                                   Span<const Name> curves) noexcept {
    if (bones.Size() > MaxBones) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = bones_.TryReserve(bones.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = component_.TryReserve(bones.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = indices_.Reserve(bones.Size()); !reserved) {
        return reserved;
    }

    for (const ControlRigBone& bone : bones) {
        if (auto added = Add(bone); !added) {
            return added;
        }
    }

    if (auto reserved = curves_.TryReserve(curves.Size()); !reserved) {
        return reserved;
    }

    for (const Name curve : curves) {
        if (!curve.IsNone()) {
            (void)curves_.TryPushBack(curve);
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigBones::Add(const ControlRigBone& bone) noexcept {
    const auto invalid = [] noexcept { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    // 소켓은 뺄 수 있지만 소켓의 자식은 없으므로 부모의 번호는 바뀌지 않는다.
    const int32 earlier = static_cast<int32>(bone.isSocket ? poseBoneCount_ : bones_.Size());
    if (bone.parent < -1 || bone.parent >= earlier || !bone.local.IsValid()) {
        return invalid();
    }

    const bool isUsable = !bone.name.IsNone() && Find(bone.name) == NoBone;
    if (bone.isSocket && !isUsable) {
        return Result<void>::Success();
    }

    if (!isUsable || (!bone.isSocket && poseBoneCount_ != bones_.Size())) {
        return invalid();
    }

    if (auto added = indices_.Insert(bone.name, static_cast<uint32>(bones_.Size())); !added) {
        return Result<void>::Failure(added.Error());
    }

    const Transform3d parent =
        bone.parent < 0 ? Transform3d::Identity() : component_[static_cast<usize>(bone.parent)];
    (void)component_.TryPushBack(PlaceRigTransform(bone.local, parent));
    (void)bones_.TryPushBack(bone);
    poseBoneCount_ += bone.isSocket ? 0 : 1;
    return Result<void>::Success();
}

uint32 ControlRigBones::Find(Name name) const noexcept {
    const uint32* const found = indices_.Find(name);
    return found != nullptr ? *found : NoBone;
}

} // namespace rocks
