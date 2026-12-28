#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>

namespace rocks {

namespace {

bool InRange(Span<const uint16> bones, uint32 boneCount) noexcept {
    for (const uint16 bone : bones) {
        if (bone >= boneCount) {
            return false;
        }
    }

    return true;
}

void Mark(Span<const uint16> bones, Array<uint8>& marks, uint8 value) noexcept {
    for (const uint16 bone : bones) {
        marks[bone] = value;
    }
}

// 부모 번호가 자식보다 작으므로 뒤에서 앞으로 한 번 돌면 조상 사슬 전체가 표시된다.
void MarkParents(const PoseSkeleton& skeleton, Array<uint8>& marks) noexcept {
    for (usize bone = marks.Size(); bone-- > 0;) {
        const int32 parent = skeleton.ParentIndex(static_cast<uint32>(bone));
        if (marks[bone] != 0 && parent >= 0) {
            marks[parent] = 1;
        }
    }
}

Result<void> Collect(const Array<uint8>& marks, Array<uint16>& out) noexcept {
    for (usize bone = 0; bone < marks.Size(); ++bone) {
        if (marks[bone] != 0) {
            if (auto pushed = out.TryPushBack(static_cast<uint16>(bone)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

RequiredBones::RequiredBones(Allocator& allocator) noexcept
    : evaluate_(allocator), component_(allocator) {
}

bool RequiredBones::Contains(uint32 bone) const noexcept {
    usize low = 0;
    usize high = evaluate_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (evaluate_[middle] < bone) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < evaluate_.Size() && evaluate_[low] == bone;
}

Result<void> BuildRequiredBones(const PoseSkeleton& skeleton, const RequiredBonesInput& input,
                                RequiredBones& out) noexcept {
    const uint32 boneCount = skeleton.BoneCount();
    if (!InRange(input.lodRequiredBones, boneCount) || !InRange(input.extraBones, boneCount) ||
        !InRange(input.excludedBones, boneCount) ||
        !InRange(input.extraAfterExclusion, boneCount) ||
        !InRange(input.componentBones, boneCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.evaluate_.GetAllocator();
    Array<uint8> marks(allocator);
    if (auto resized = marks.TryResize(boneCount); !resized) {
        return resized;
    }

    // 1. LOD 필요 본 ∪ 가상 본과 그 원본·대상 ∪ 제거 앞 추가 본.
    Mark(input.lodRequiredBones, marks, 1);
    for (const PoseVirtualBone& virtualBone : skeleton.VirtualBones()) {
        marks[virtualBone.bone] = 1;
        marks[virtualBone.source] = 1;
        marks[virtualBone.target] = 1;
    }

    Mark(input.extraBones, marks, 1);
    // 2. 숨긴 본을 뺀다(UE ExcludeHiddenBones).
    Mark(input.excludedBones, marks, 0);
    // 3. 늘 애니메이션하는 소켓 본과 제거 뒤 추가 본(UE GetSocketRequiredBones·그림자).
    for (const PoseSocket& socket : skeleton.Sockets()) {
        if (socket.bone >= 0 && socket.forceAlwaysAnimated) {
            marks[socket.bone] = 1;
        }
    }

    Mark(input.extraAfterExclusion, marks, 1);
    // 4. 부모를 채운다(UE EnsureParentsPresent).
    MarkParents(skeleton, marks);
    RequiredBones built(allocator);
    if (auto collected = Collect(marks, built.evaluate_); !collected) {
        return collected;
    }

    // 5. component 목록 = 평가 목록 ∪ 나머지 소켓 본 ∪ componentBones, 부모 채움.
    Mark(input.componentBones, marks, 1);
    for (const PoseSocket& socket : skeleton.Sockets()) {
        if (socket.bone >= 0 && !socket.forceAlwaysAnimated) {
            marks[socket.bone] = 1;
        }
    }

    MarkParents(skeleton, marks);
    if (auto collected = Collect(marks, built.component_); !collected) {
        return collected;
    }

    out = Move(built);
    return Result<void>::Success();
}

Result<void> BuildBoneChains(const PoseSkeleton& skeleton, Span<const uint16> bones,
                             RequiredBones& out) noexcept {
    if (!InRange(bones, skeleton.BoneCount())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.evaluate_.GetAllocator();
    Array<uint8> marks(allocator);
    if (auto resized = marks.TryResize(skeleton.BoneCount()); !resized) {
        return resized;
    }

    Mark(bones, marks, 1);
    // 부모와 가상 본의 대상은 늘 앞 번호이므로 뒤에서부터 한 번 보면 끝난다. 가상 본의 원본은
    // 부모다.
    const Span<const PoseVirtualBone> virtualBones = skeleton.VirtualBones();
    const usize rawCount = skeleton.RawBoneCount();
    for (usize bone = marks.Size(); bone-- > 0;) {
        if (marks[bone] == 0) {
            continue;
        }

        if (const int32 parent = skeleton.ParentIndex(static_cast<uint32>(bone)); parent >= 0) {
            marks[static_cast<usize>(parent)] = 1;
        }

        if (bone >= rawCount) {
            marks[virtualBones[bone - rawCount].target] = 1;
        }
    }

    RequiredBones built(allocator);
    if (auto collected = Collect(marks, built.evaluate_); !collected) {
        return collected;
    }

    if (auto collected = Collect(marks, built.component_); !collected) {
        return collected;
    }

    out = Move(built);
    return Result<void>::Success();
}

Result<void> FilterRequiredBones(const RequiredBones& source, Span<const uint8> marks,
                                 RequiredBones& out) noexcept {
    ROCKS_ASSERT(&source != &out);
    if (auto reserved = out.evaluate_.TryReserve(source.evaluate_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.component_.TryReserve(source.evaluate_.Size()); !reserved) {
        return reserved;
    }

    out.evaluate_.Clear();
    out.component_.Clear();
    for (const uint16 bone : source.evaluate_) {
        ROCKS_ASSERT(bone < marks.Size());
        if (marks[bone] != 0) {
            // 앞에서 용량을 잡았다.
            (void)out.evaluate_.TryPushBack(bone);
            (void)out.component_.TryPushBack(bone);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
