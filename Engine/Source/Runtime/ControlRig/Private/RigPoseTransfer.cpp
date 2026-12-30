#include "RigBoneParent.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigPoseTransfer.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

constexpr uint32 NoPair = NumericLimits<uint32>::Max();

static_assert(sizeof(Transform3f) == 10 * sizeof(float), "Poses are compared as bytes");

bool IsChosen(Span<const Name> names, Name name) noexcept {
    for (const Name each : names) {
        if (each == name) {
            return true;
        }
    }

    return names.IsEmpty();
}

// 회전의 길이를 맞추고 float로 줄인다. 거짓이면 쓸 수 없는 값이다.
bool TryNarrow(const Transform3d& value, Transform3f& out) noexcept {
    out = Transform3d(NormalizedRigRotation(value.rotation), value.translation, value.scale)
              .RoundToTransform3f();
    return value.rotation.IsFinite() && out.IsValid();
}

} // namespace

RigPoseTransfer::RigPoseTransfer(Allocator& allocator) noexcept
    : pairs_(allocator), pairOfBone_(allocator), readOrder_(allocator), component_(allocator),
      marks_(allocator), written_(allocator) {
}

Result<void> RigPoseTransfer::Bind(const RigHierarchy& hierarchy,
                                   const SharedPtr<const ControlRigBones>& bones,
                                   const RigPoseTransferOptions& options) noexcept {
    pairs_.Clear();
    readOrder_.Clear();
    written_.Clear();
    bones_ = bones;
    resetsToInitial_ = options.resetsToInitial;
    const usize count = bones->PoseBoneCount();
    if (auto resized = pairOfBone_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = component_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = marks_.TryResize(count); !resized) {
        return resized;
    }

    if (auto reserved = written_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto added = AddPairs(hierarchy, options); !added) {
        return added;
    }

    ChooseSpaces(hierarchy);
    return Result<void>::Success();
}

Result<void> RigPoseTransfer::AddPairs(const RigHierarchy& hierarchy,
                                       const RigPoseTransferOptions& options) noexcept {
    for (uint32 bone = 0; bone < bones_->PoseBoneCount(); ++bone) {
        const Name name = bones_->Bones()[bone].name;
        pairOfBone_[bone] = NoPair;
        Pair pair;
        pair.element = hierarchy.Find(RigElementKey{RigElementKind::Bone, name});
        pair.bone = static_cast<uint16>(bone);
        pair.isInput = options.transfersPose && IsChosen(options.inputBones, name);
        pair.isOutput = IsChosen(options.outputBones, name);
        if (pair.element == RigHierarchy::NoElement || (!pair.isInput && !pair.isOutput)) {
            continue;
        }

        const uint32 index = static_cast<uint32>(pairs_.Size());
        pairOfBone_[bone] = index;
        if (auto added = pairs_.TryPushBack(pair); !added) {
            return added;
        }

        if (!pair.isInput) {
            continue;
        }

        if (auto added = readOrder_.TryPushBack(index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void RigPoseTransfer::ChooseSpaces(const RigHierarchy& hierarchy) noexcept {
    needsReadPlaces_ = false;
    needsWritePlaces_ = false;
    for (Pair& pair : pairs_) {
        const int32 parent = bones_->Bones()[pair.bone].parent;
        const uint32 index = parent < 0 ? NoPair : pairOfBone_[static_cast<usize>(parent)];
        const Pair* const parentPair = index == NoPair ? nullptr : &pairs_[index];
        const bool isSame =
            HasSameParent(hierarchy, pair.element, *bones_, pair.bone, RigPoseKind::Initial);
        // 부모를 함께 옮기지 않으면 부모 기준의 자세가 같아도 자리는 다르다.
        pair.readsLocal = isSame && (parent < 0 || (parentPair != nullptr && parentPair->isInput));
        pair.writesLocal =
            isSame && (parent < 0 || (parentPair != nullptr && parentPair->isOutput));
        needsReadPlaces_ = needsReadPlaces_ || (pair.isInput && !pair.readsLocal);
        needsWritePlaces_ = needsWritePlaces_ || (pair.isOutput && !pair.writesLocal);
    }
}

void RigPoseTransfer::SortReads(const RigHierarchy& rig) noexcept {
    // 컨트롤 아래의 본은 컨트롤의 부모가 바뀌면 차례도 바뀐다.
    bool isSorted = true;
    uint32 previous = 0;
    for (const uint32 index : readOrder_) {
        const uint32 rank = rig.ParentRank(pairs_[index].element);
        isSorted = isSorted && rank >= previous;
        previous = rank;
    }

    if (!isSorted) {
        algo::Sort(readOrder_.View(), [&](uint32 left, uint32 right) noexcept {
            return rig.ParentRank(pairs_[left].element) < rig.ParentRank(pairs_[right].element);
        });
    }
}

Transform3d RigPoseTransfer::ParentPlace(uint32 bone) const noexcept {
    const int32 parent = bones_->Bones()[bone].parent;
    return parent < 0 ? Transform3d::Identity() : component_[static_cast<usize>(parent)];
}

void RigPoseTransfer::PlaceBone(uint32 bone, const Transform3f& local) noexcept {
    component_[bone] = PlaceRigTransform(local.ToTransform3d(), ParentPlace(bone));
}

void RigPoseTransfer::Read(Span<const Transform3f> pose, Span<const uint16> bones,
                           RigHierarchy& rig) noexcept {
    ROCKS_ASSERT(bones_ && pose.Size() == bones_->PoseBoneCount());
    if (resetsToInitial_) {
        (void)rig.ResetToInitial(RigElementKind::Bone);
    }

    platform::MemoryZero(marks_.Data(), marks_.Size());
    for (const uint16 bone : bones) {
        marks_[bone] = 1;
        if (needsReadPlaces_) {
            PlaceBone(bone, pose[bone]);
        }
    }

    SortReads(rig);
    for (const uint32 index : readOrder_) {
        const Pair& pair = pairs_[index];
        if (marks_[pair.bone] == 0) {
            // 앞의 결과에 다시 더해지지 않게 한다.
            (void)rig.SetTransform(
                pair.element, rig.Transform(pair.element, RigSpace::Local, RigPoseKind::Initial),
                RigSpace::Local);
        } else if (pair.readsLocal) {
            (void)rig.SetTransform(pair.element, pose[pair.bone].ToTransform3d(), RigSpace::Local);
        } else {
            (void)rig.SetTransform(pair.element, component_[pair.bone], RigSpace::Global);
        }
    }

    // 넣은 값이 아니라 rig에서 도로 읽은 값과 견준다. rig는 회전의 길이를 맞춘다. 부모를 넣지 않고
    // 쓰기만 하면 부모 기준의 자세가 pose와 다르므로 견주지 않고 언제나 쓴다.
    for (Pair& pair : pairs_) {
        const bool isComparable = pair.readsLocal || !pair.writesLocal;
        pair.isKept = pair.isInput && pair.isOutput && isComparable && marks_[pair.bone] != 0 &&
                      TryNarrow(rig.Transform(pair.element, pair.writesLocal ? RigSpace::Local
                                                                             : RigSpace::Global),
                                pair.kept);
    }
}

Span<const uint16> RigPoseTransfer::Write(const RigHierarchy& rig, Span<const uint16> bones,
                                          Span<Transform3f> pose, bool& isRejected) noexcept {
    ROCKS_ASSERT(bones_ && pose.Size() == bones_->PoseBoneCount());
    isRejected = false;
    written_.Clear();
    for (const uint16 bone : bones) {
        // 표시는 이 본이나 조상을 썼다는 것이다.
        const int32 parent = bones_->Bones()[bone].parent;
        bool isMoved = parent >= 0 && marks_[static_cast<usize>(parent)] == 2;
        const uint32 index = pairOfBone_[bone];
        if (index != NoPair && pairs_[index].isOutput) {
            const Pair& pair = pairs_[index];
            const Transform3d value =
                rig.Transform(pair.element, pair.writesLocal ? RigSpace::Local : RigSpace::Global);
            Transform3f narrow;
            const bool isUsable = TryNarrow(value, narrow);
            const bool isSame = isUsable && pair.isKept &&
                                platform::MemoryEquals(&narrow, &pair.kept, sizeof(narrow));
            // component 기준의 자리는 조상이 움직이면 부모 기준의 자세를 고쳐야 그대로다.
            if (!isSame || (!pair.writesLocal && isMoved)) {
                const bool isWritten =
                    isUsable &&
                    (pair.writesLocal || TryNarrow(RemoveRigTransform(value, ParentPlace(bone),
                                                                      pose[bone].ToTransform3d()),
                                                   narrow));
                isRejected = isRejected || !isWritten;
                if (isWritten) {
                    pose[bone] = narrow;
                    (void)written_.TryPushBack(bone);
                    isMoved = true;
                }
            }
        }

        marks_[bone] = isMoved ? 2 : 1;
        if (needsWritePlaces_) {
            PlaceBone(bone, pose[bone]);
        }
    }

    return written_.View();
}

} // namespace rocks
