#include "MeshAssemblyPlacement.h"

#include <Core/Math/MathUtility.h>

namespace rocks::mesh_cook {

namespace {

namespace mesh_assembly_placement {

Vec3d Turn(const MeshPlacement& placement, const Vec3d& vector) noexcept {
    return placement.axes[0] * vector.x + placement.axes[1] * vector.y +
           placement.axes[2] * vector.z;
}

double WeightSum(Span<const MeshAssemblyBone> influences) noexcept {
    double sum = 0.0;
    for (const MeshAssemblyBone& influence : influences) {
        sum += static_cast<double>(influence.weight);
    }

    return sum;
}

} // namespace mesh_assembly_placement

} // namespace

MeshPlacement PlacementOf(const Transform& transform) noexcept {
    MeshPlacement placement;
    for (Vec3d& axis : placement.axes) {
        axis = transform.TransformVector(axis);
    }

    placement.origin = transform.translation;
    return placement;
}

Vec3d PlacePoint(const MeshPlacement& placement, const Vec3d& point) noexcept {
    return mesh_assembly_placement::Turn(placement, point) + placement.origin;
}

MeshPlacement CombinePlacements(const MeshPlacement& inner, const MeshPlacement& outer) noexcept {
    MeshPlacement combined;
    for (usize axis = 0; axis < 3; ++axis) {
        combined.axes[axis] = mesh_assembly_placement::Turn(outer, inner.axes[axis]);
    }

    combined.origin = PlacePoint(outer, inner.origin);
    return combined;
}

PolyteAttachmentTransform AttachmentTransformOf(const MeshPlacement& placement) noexcept {
    PolyteAttachmentTransform transform;
    transform.axisX = Vec3(placement.axes[0]);
    transform.axisY = Vec3(placement.axes[1]);
    transform.axisZ = Vec3(placement.axes[2]);
    transform.origin = Vec3(placement.origin);
    return transform;
}

bool IsMeshAssemblyTransformValid(const Transform& transform) noexcept {
    return transform.IsValid() &&
           IsPolyteAttachmentValid(AttachmentTransformOf(PlacementOf(transform)));
}

const char* FindMeshAssemblyBonesProblem(const BoneHierarchy& bones,
                                         Span<const MeshAssemblyBone> influences) noexcept {
    if (influences.IsEmpty()) {
        return "an attachment of a skeletal mesh names no bone";
    }

    for (const MeshAssemblyBone& influence : influences) {
        if (!math::IsFinite(influence.weight) || influence.weight < 0.0f) {
            return "an attachment has a bone weight that is negative or not finite";
        }

        if (FindBoneIndex(bones, influence.name) < 0) {
            return "an attachment names a bone that the mesh does not have";
        }
    }

    return mesh_assembly_placement::WeightSum(influences) > 0.0
               ? nullptr
               : "the bone weights of an attachment add up to zero";
}

Result<void> ReadBindPoses(const BoneHierarchy& bones, Array<Mat4d>& out) noexcept {
    const usize count = bones.bones.Size();
    out.Clear();
    if (bones.referencePose.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = bones.bones[bone].parentIndex;
        if (parent >= static_cast<int32>(bone)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Mat4d local = bones.referencePose[bone].ToMatrix();
        (void)out.TryPushBack(parent < 0 ? local : local * out[static_cast<usize>(parent)]);
    }

    return Result<void>::Success();
}

MeshPlacement PlaceOnBones(const MeshPlacement& placement, const BoneHierarchy& bones,
                           Span<const Mat4d> bindPoses,
                           Span<const MeshAssemblyBone> influences) noexcept {
    MeshPlacement blended;
    for (Vec3d& axis : blended.axes) {
        axis = Vec3d(0.0, 0.0, 0.0);
    }

    const double scale = 1.0 / mesh_assembly_placement::WeightSum(influences);
    const MeshPlacement unit;
    for (const MeshAssemblyBone& influence : influences) {
        const Mat4d& bind = bindPoses[static_cast<usize>(FindBoneIndex(bones, influence.name))];
        const double weight = static_cast<double>(influence.weight) * scale;
        for (usize axis = 0; axis < 3; ++axis) {
            blended.axes[axis] =
                blended.axes[axis] + bind.TransformVector(unit.axes[axis]) * weight;
        }

        blended.origin = blended.origin + bind.TransformPoint(Vec3d(0.0, 0.0, 0.0)) * weight;
    }

    return CombinePlacements(placement, blended);
}

} // namespace rocks::mesh_cook
