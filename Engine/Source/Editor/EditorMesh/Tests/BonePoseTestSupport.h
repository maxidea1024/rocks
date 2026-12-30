#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonPose.h"
#include "../Private/Skeleton/SkeletonPoseSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

// 본에 자세를 더하는 시험이 함께 쓰는 미리보기 대역이다(Docs/Design/MeshEditor 17.13절).
namespace rocks::bone_pose_test {

// 관절 하나다. 변환은 부모에서 본 값이다.
struct BoneSpec {
    Name name{};
    int32 parent = NoParentBone;
    // 재생 중인 자세다.
    Transform local{};
    bool evaluated = true;
    bool isVirtual = false;
    // 비면 local과 같다.
    Optional<Transform> reference{};
};

// specs의 자세에 offsets를 더한 것을 컴포넌트와 같은 방식으로 셈해 pose에 넣는다. 자리는
// 컴포넌트처럼 float이다.
inline bool FillBonePose(Span<const BoneSpec> specs, editor::SkeletonPoseKey key,
                         Span<const PreviewBoneOffset> offsets,
                         editor::SkeletonPose& pose) noexcept {
    Allocator& allocator = pose.GetAllocator();
    Array<editor::SkeletonJoint> joints(allocator);
    Array<Transform3f> places(allocator);
    Array<Transform3f> bases(allocator);
    Array<Transform3f> references(allocator);
    for (const BoneSpec& spec : specs) {
        const auto kind =
            spec.isVirtual ? editor::SkeletonItemKind::VirtualBone : editor::SkeletonItemKind::Bone;
        const Transform3f parent =
            spec.parent >= 0 ? places[static_cast<usize>(spec.parent)] : Transform3f();
        const Transform3f played = spec.local.RoundToTransform3f();
        Transform3f local = played;
        for (const PreviewBoneOffset& offset : offsets) {
            if (!spec.isVirtual && offset.bone == spec.name) {
                local =
                    Transform3f::MultiplyDiscardShear(offset.offset.RoundToTransform3f(), played);
            }
        }

        if (!joints.TryPushBack({.ref = {.kind = kind, .name = spec.name},
                                 .parent = spec.parent,
                                 .evaluated = spec.evaluated}) ||
            !places.TryPushBack(Transform3f::MultiplyDiscardShear(local, parent)) ||
            !bases.TryPushBack(Transform3f::MultiplyDiscardShear(played, parent)) ||
            !references.TryPushBack(spec.reference.ValueOr(spec.local).RoundToTransform3f())) {
            return false;
        }
    }

    if (!pose.SetJoints(key, Move(joints)) || !pose.SetReferences(references.View()) ||
        !pose.SetTransforms(places.View())) {
        return false;
    }

    for (uint32 joint = 0; joint < bases.Size(); ++joint) {
        pose.SetBase(joint, bases[joint].ToTransform());
    }

    return true;
}

// 시험이 자세를 정하는 미리보기다. 컴포넌트처럼 더한 자세를 다음 프레임(Apply)에야 따른다.
class PosedPreview final : public editor::SkeletonPoseSource {
public:
    explicit PosedPreview(Allocator& allocator) noexcept : bones(allocator), applied_(allocator) {
    }

    // 다음 프레임이다.
    bool Apply(Span<const PreviewBoneOffset> offsets) noexcept {
        applied_.Clear();
        return applied_.TryAppend(offsets).IsOk();
    }

    Result<void> Read(editor::SkeletonPose& pose) const noexcept override {
        pose.Clear();
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        if (!key.HasValue()) {
            return Result<void>::Success();
        }

        return FillBonePose(bones.View(), key.Value(), applied_.View(), pose)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<BoneSpec> bones;
    // 비면 그리는 메시가 없다.
    Optional<editor::SkeletonPoseKey> key{editor::SkeletonPoseKey{.generation = 1, .lod = 0}};
    ErrorCode failure = ErrorCode::None;

private:
    Array<PreviewBoneOffset> applied_;
};

} // namespace rocks::bone_pose_test

#endif // ROCKS_WITH_EDITOR_DATA
