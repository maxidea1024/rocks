#include "SkinPoseBake.h"

#include <Core/Math/Matrix4.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>

#include "MeshBuildInternal.h"

// 뺀 본의 pose 굽기(Docs/Design/MeshAnimationAssets 6.8.7절 4)다.
namespace rocks::skin_pose_bake {

namespace {

namespace skin_pose_bake_file {

// 옮긴 정점 값이다. 모두 성공한 뒤 메시와 바꾼다.
struct Moved {
    explicit Moved(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), tangents(allocator), binormalSigns(allocator) {
    }

    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<Vec3> tangents;
    Array<float> binormalSigns;
    bool any = false;
};

struct Job {
    const BoneHierarchy& bones;
    Span<const Transform> pose;
    Span<const uint16> replacements;
    Allocator& scratch;
    const SkinnedMeshBuildResult& mesh;
    Moved& out;
    Result<void> status = Result<void>::Success();
};

bool SameTransform(const Transform& a, const Transform& b) noexcept {
    return platform::MemoryEquals(&a, &b, sizeof(Transform));
}

// 정점 하나를 옮긴다. 움직인 본의 영향이 없으면 거짓이고 값은 그대로다.
bool MoveVertex(const Job& job, Span<const BoneMove> moves, uint32 vertex) noexcept {
    const SkinnedMeshBuildResult& skin = job.mesh;
    const StaticMeshBuildResult& mesh = skin.mesh;
    const Vec3d position = Vec3d(mesh.positions[vertex]);
    const Vec3d normal = Vec3d(mesh.normals[vertex]);
    const Vec3d tangent = Vec3d(mesh.tangents[vertex]);
    const Vec3d binormal = Cross(normal, tangent) * static_cast<double>(mesh.binormalSigns[vertex]);
    Vec3d movedPosition = position;
    Vec3d movedNormal = normal;
    Vec3d movedTangent = tangent;
    Vec3d movedBinormal = binormal;
    bool moved = false;
    const Span<const BoneInfluence> influences = skin.influences.View().Slice(
        static_cast<usize>(vertex) * skin.influencesPerVertex, skin.influencesPerVertex);
    for (const BoneInfluence& influence : influences) {
        const BoneMove& move = moves[skin.boneMap[influence.boneIndex]];
        if (influence.weight == 0 || !move.moved) {
            continue;
        }

        const double weight =
            static_cast<double>(influence.weight) / static_cast<double>(skin.weightTotal);
        movedPosition = movedPosition + (move.matrix.TransformPoint(position) - position) * weight;
        movedNormal = movedNormal + (move.matrix.TransformVector(normal) - normal) * weight;
        movedTangent = movedTangent + (move.matrix.TransformVector(tangent) - tangent) * weight;
        movedBinormal = movedBinormal + (move.matrix.TransformVector(binormal) - binormal) * weight;
        moved = true;
    }

    if (moved) {
        Vec3 normalOut = Vec3(movedNormal);
        Vec3 tangentOut = Vec3(movedTangent);
        Vec3 binormalOut = Vec3(movedBinormal);
        const bool hasNormal = mesh_build::NormalizeInPlace(normalOut);
        const bool hasTangent = mesh_build::NormalizeInPlace(tangentOut);
        const bool hasBinormal = mesh_build::NormalizeInPlace(binormalOut);
        job.out.positions[vertex] = Vec3(movedPosition);
        // 길이가 없어진 방향은 원래 값이다. 그때는 기저를 다시 볼 수 없으므로 부호도 원래 값이다.
        if (hasNormal) {
            job.out.normals[vertex] = normalOut;
        }

        if (hasTangent) {
            job.out.tangents[vertex] = tangentOut;
        }

        if (hasNormal && hasTangent && hasBinormal) {
            job.out.binormalSigns[vertex] =
                mesh_build::BasisDeterminantSign(tangentOut, binormalOut, normalOut);
        }
    }

    return moved;
}

Result<void> MoveVertices(const Job& job) noexcept {
    const StaticMeshBuildResult& mesh = job.mesh.mesh;
    Array<BoneMove> moves(job.scratch);
    if (auto found = FindBoneMoves(job.bones, job.pose, job.replacements,
                                   job.mesh.inverseBindMatrices.View(), job.scratch, moves);
        !found) {
        return found;
    }

    if (!job.out.positions.TryAppend(mesh.positions.View()) ||
        !job.out.normals.TryAppend(mesh.normals.View()) ||
        !job.out.tangents.TryAppend(mesh.tangents.View()) ||
        !job.out.binormalSigns.TryAppend(mesh.binormalSigns.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 vertex = 0; vertex < mesh.VertexCount(); ++vertex) {
        if (!MoveVertex(job, moves.View(), vertex)) {
            continue;
        }

        job.out.any = true;
        if (!job.out.positions[vertex].IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

bool IsFinitePose(const Transform& pose) noexcept {
    return pose.rotation.IsFinite() && pose.translation.IsFinite() && pose.scale.IsFinite();
}

} // namespace skin_pose_bake_file

} // namespace

bool ValidPose(const BoneHierarchy& bones, const SkinnedMeshBuildResult& mesh,
               Span<const Transform> pose) noexcept {
    if (pose.IsEmpty()) {
        return true;
    }

    const usize count = bones.bones.Size();
    if (pose.Size() != count || bones.referencePose.Size() != count ||
        mesh.inverseBindMatrices.Size() != count) {
        return false;
    }

    for (const Transform& local : pose) {
        if (!skin_pose_bake_file::IsFinitePose(local)) {
            return false;
        }
    }

    return true;
}

Result<void> FindBoneMoves(const BoneHierarchy& bones, Span<const Transform> pose,
                           Span<const uint16> replacements, Span<const Mat4d> inverseBind,
                           Allocator& scratch, Array<BoneMove>& moves) noexcept {
    const usize count = bones.bones.Size();
    Array<Mat4d> reference(scratch);
    Array<Mat4d> component(scratch);
    if (!reference.TryResize(count) || !component.TryResize(count) || !moves.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = bones.bones[bone].parentIndex;
        const Mat4d local = bones.referencePose[bone].ToMatrix();
        reference[bone] =
            parent == NoParentBone ? local : local * reference[static_cast<usize>(parent)];
        component[bone] = reference[bone];
        // 루트는 빠지지 않는다. 남은 본은 기준 pose 그대로다.
        if (replacements[bone] == bone || parent == NoParentBone) {
            continue;
        }

        const bool moved =
            moves[static_cast<usize>(parent)].moved ||
            !skin_pose_bake_file::SameTransform(pose[bone], bones.referencePose[bone]);
        if (moved) {
            component[bone] = pose[bone].ToMatrix() * component[static_cast<usize>(parent)];
            moves[bone].matrix = inverseBind[bone] * component[bone];
            moves[bone].moved = true;
        }
    }

    return Result<void>::Success();
}

Result<void> BakeRemovedBones(const BoneHierarchy& bones, Span<const Transform> pose,
                              Span<const uint16> replacements, Allocator& scratch,
                              SkinnedMeshBuildResult& mesh) noexcept {
    skin_pose_bake_file::Moved moved(mesh.influences.GetAllocator());
    skin_pose_bake_file::Job job{bones, pose, replacements, scratch, mesh, moved};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& bake = *static_cast<skin_pose_bake_file::Job*>(context);
            bake.status = skin_pose_bake_file::MoveVertices(bake);
        },
        &job);
    if (!job.status) {
        return Result<void>::Failure(job.status.Error());
    }

    if (moved.any) {
        mesh.mesh.positions = Move(moved.positions);
        mesh.mesh.normals = Move(moved.normals);
        mesh.mesh.tangents = Move(moved.tangents);
        mesh.mesh.binormalSigns = Move(moved.binormalSigns);
        mesh.mesh.bounds = mesh_build::ComputeBounds(mesh.mesh.positions.View(),
                                                     Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 0.0));
    }

    return Result<void>::Success();
}

} // namespace rocks::skin_pose_bake
