#include "SkinBoneReplacement.h"

#include <MeshSource/MeshSourceTypes.h>
#include <Platform/FloatingPointEnvironment.h>
#include <PolyteData/PolyteAttachmentTransform.h>

#include "SkinPoseBake.h"

namespace rocks::skin_bones {

namespace {

namespace skin_bone_replacement {

Vec3 Blend(const PolyteAttachment& attachment, Span<const skin_pose_bake::BoneMove> moves,
           const Vec3& value, bool point) noexcept {
    const Vec3d from(value);
    Vec3d moved = from;
    for (uint32 at = 0; at < attachment.influenceCount; ++at) {
        const skin_pose_bake::BoneMove& move = moves[attachment.bones[at]];
        if (!move.moved) {
            continue;
        }

        const double weight =
            static_cast<double>(attachment.weights[at]) / static_cast<double>(BoneWeightTotal);
        const Vec3d to =
            point ? move.matrix.TransformPoint(from) : move.matrix.TransformVector(from);
        moved = moved + (to - from) * weight;
    }

    return Vec3(moved);
}

void Bake(Span<const skin_pose_bake::BoneMove> moves, PolyteAttachment& attachment) noexcept {
    PolyteAttachmentTransform& transform = attachment.transform;
    transform.axisX = Blend(attachment, moves, transform.axisX, false);
    transform.axisY = Blend(attachment, moves, transform.axisY, false);
    transform.axisZ = Blend(attachment, moves, transform.axisZ, false);
    transform.origin = Blend(attachment, moves, transform.origin, true);
}

// 본을 바꾸고, 같은 본이 되면 가중치를 더하고, 다시 가중치가 큰 것부터 놓는다(같으면 본 번호 순).
void Replace(Span<const uint16> replacements, PolyteAttachment& attachment) noexcept {
    PolyteAttachment replaced = attachment;
    replaced.influenceCount = 0;
    for (uint32 at = 0; at < PolyteMaxInfluences; ++at) {
        replaced.bones[at] = 0;
        replaced.weights[at] = 0;
    }

    for (uint32 at = 0; at < attachment.influenceCount; ++at) {
        const uint16 bone = replacements[attachment.bones[at]];
        uint32 slot = 0;
        while (slot < replaced.influenceCount && replaced.bones[slot] != bone) {
            ++slot;
        }

        replaced.influenceCount += slot == replaced.influenceCount ? 1 : 0;
        replaced.bones[slot] = bone;
        replaced.weights[slot] =
            static_cast<uint16>(replaced.weights[slot] + attachment.weights[at]);
    }

    for (uint32 at = 1; at < replaced.influenceCount; ++at) {
        for (uint32 slot = at; slot != 0; --slot) {
            const uint16 weight = replaced.weights[slot];
            const uint16 bone = replaced.bones[slot];
            const uint16 aheadWeight = replaced.weights[slot - 1];
            const uint16 aheadBone = replaced.bones[slot - 1];
            if (aheadWeight > weight || (aheadWeight == weight && aheadBone < bone)) {
                break;
            }

            replaced.weights[slot] = aheadWeight;
            replaced.bones[slot] = aheadBone;
            replaced.weights[slot - 1] = weight;
            replaced.bones[slot - 1] = bone;
        }
    }

    attachment = replaced;
}

struct BakeJob {
    const BoneHierarchy& bones;
    Span<const Transform> pose;
    Span<const Mat4d> inverseBind;
    Span<const uint16> replacements;
    Allocator& scratch;
    Span<PolyteAttachment> attachments;
    Result<void> status = Result<void>::Success();
};

Result<void> BakeAll(const BakeJob& job) noexcept {
    Array<skin_pose_bake::BoneMove> moves(job.scratch);
    if (auto found = skin_pose_bake::FindBoneMoves(job.bones, job.pose, job.replacements,
                                                   job.inverseBind, job.scratch, moves);
        !found) {
        return found;
    }

    for (PolyteAttachment& attachment : job.attachments) {
        Bake(moves.View(), attachment);
        if (!IsPolyteAttachmentValid(attachment.transform)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace skin_bone_replacement

} // namespace

Result<bool> FindReplacements(const BoneHierarchy& bones, Span<const Name> bonesToRemove,
                              Array<uint16>& replacements) noexcept {
    const usize count = bones.bones.Size();
    if (auto resized = replacements.TryResize(count); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (usize bone = 0; bone < count; ++bone) {
        replacements[bone] = static_cast<uint16>(bone);
    }

    // 뺄 본은 먼저 부모를 적는다. 부모가 앞에 있으므로 차례로 따라가면 남은 조상이 된다.
    bool removes = false;
    for (const Name& name : bonesToRemove) {
        const int32 bone = FindBoneIndex(bones, name);
        if (bone >= 0 && bones.bones[static_cast<usize>(bone)].parentIndex != NoParentBone) {
            replacements[static_cast<usize>(bone)] =
                static_cast<uint16>(bones.bones[static_cast<usize>(bone)].parentIndex);
            removes = true;
        }
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = bones.bones[bone].parentIndex;
        if (parent == NoParentBone) {
            continue;
        }

        const uint16 ancestor = replacements[static_cast<usize>(parent)];
        if (replacements[bone] != bone || ancestor != parent) {
            replacements[bone] = ancestor;
        }
    }

    return Result<bool>::Success(removes);
}

Result<void> RemoveAttachmentBones(const BoneHierarchy& bones, Span<const Name> bonesToRemove,
                                   Span<const Transform> pose, Span<const Mat4d> inverseBind,
                                   Allocator& scratch,
                                   Span<PolyteAttachment> attachments) noexcept {
    using namespace skin_bone_replacement;
    Array<uint16> replacements(scratch);
    auto removes = FindReplacements(bones, bonesToRemove, replacements);
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    if (!removes.Value()) {
        return Result<void>::Success();
    }

    // 굽는 것은 본을 바꾸기 전의 영향이다.
    if (!pose.IsEmpty()) {
        BakeJob job{bones, pose, inverseBind, replacements.View(), scratch, attachments};
        platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                auto& bake = *static_cast<BakeJob*>(context);
                bake.status = BakeAll(bake);
            },
            &job);
        if (!job.status) {
            return Result<void>::Failure(job.status.Error());
        }
    }

    for (PolyteAttachment& attachment : attachments) {
        Replace(replacements.View(), attachment);
    }

    return Result<void>::Success();
}

} // namespace rocks::skin_bones
