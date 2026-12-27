#include "RetargetSourcePose.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "OpenedRetarget.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetargetTools/ClipRetarget.h>

namespace rocks::clip_retarget {

namespace {

// 짓는 이름의 칸이다. 에셋 이름 하나에 번호를 붙인 것이 들어간다.
constexpr usize PoseNameBytes = 96;
// 이름이 이미 있을 때 붙이는 첫 번호다.
constexpr uint32 FirstNameNumber = 2;

bool IsNearVector(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return (a - b).GetAbs().MaxComponent() <= tolerance;
}

// q와 −q는 같은 회전이다.
bool IsNearRotation(const Quatd& a, const Quatd& b, double tolerance) noexcept {
    const double side = Dot(a, b) < 0.0 ? -1.0 : 1.0;
    return math::Abs(a.x - side * b.x) <= tolerance && math::Abs(a.y - side * b.y) <= tolerance &&
           math::Abs(a.z - side * b.z) <= tolerance && math::Abs(a.w - side * b.w) <= tolerance;
}

bool IsNearTransform(const Transform& a, const Transform& b) noexcept {
    return IsNearVector(a.translation, b.translation, ClipRetargetTranslationTolerance) &&
           IsNearRotation(a.rotation, b.rotation, ClipRetargetRotationTolerance) &&
           IsNearVector(a.scale, b.scale, ClipRetargetScaleTolerance);
}

// 틀 때 클립을 만든 pose와 메시를 견주는 방식인지다.
bool ComparesProportions(BoneTranslationRetarget mode) noexcept {
    return mode == BoneTranslationRetarget::AnimationScaled ||
           mode == BoneTranslationRetarget::AnimationRelative ||
           mode == BoneTranslationRetarget::OrientAndScale;
}

// 뼈대의 본 차례로 놓은 메시의 기준 local이다. 메시에 없는 본은 뼈대의 것이다.
Result<void> ReadMeshPose(const Skeleton& skeleton, const SkeletalMesh& mesh,
                          Array<Transform>& out) noexcept {
    if (auto copied = out.TryAppend(skeleton.bones.referencePose.View()); !copied) {
        return copied;
    }

    for (usize bone = 0; bone < out.Size(); ++bone) {
        const int32 found = FindBoneIndex(mesh.bones, skeleton.bones.bones[bone].name);
        if (found != NoParentBone) {
            out[bone] = mesh.bones.referencePose[static_cast<usize>(found)];
        }
    }

    return Result<void>::Success();
}

bool NeedsSourcePose(const Skeleton& skeleton, Span<const Transform> pose) noexcept {
    for (usize bone = 0; bone < pose.Size(); ++bone) {
        if (ComparesProportions(skeleton.retargetModes[bone]) &&
            !IsNearTransform(pose[bone], skeleton.bones.referencePose[bone])) {
            return true;
        }
    }

    return false;
}

bool IsSamePose(Span<const Transform> a, Span<const Transform> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize bone = 0; bone < a.Size(); ++bone) {
        if (!IsNearTransform(a[bone], b[bone])) {
            return false;
        }
    }

    return true;
}

bool HasPoseNamed(const Skeleton& skeleton, Name name) noexcept {
    for (const NamedReferencePose& named : skeleton.retargetSources) {
        if (named.name == name) {
            return true;
        }
    }

    return false;
}

Result<Name> MakePoseName(const Skeleton& skeleton, StringView meshName, NamePool& names) noexcept {
    auto name = names.TryIntern(meshName);
    for (uint32 number = FirstNameNumber;
         name && (name.Value().IsNone() || HasPoseNamed(skeleton, name.Value())); ++number) {
        StringBuilder<PoseNameBytes> text(skeleton.retargetSources.GetAllocator());
        text.AppendFormat("{}_{}", meshName, number);
        if (auto written = text.Status(); !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = names.TryIntern(text.View());
    }

    return name;
}

// 색인에 있는 경로나 아직 저장하지 않은 에셋의 경로에서 이름을 읽는다.
StringView AssetName(EditorPackageSet& set, AssetId id) noexcept {
    StringView path;
    if (auto entry = set.Index()->FindById(id); entry) {
        path = entry.Value()->path.View();
    } else if (const EditorPackageInfo* info = set.Find(id); info != nullptr) {
        path = info->logicalPath.View();
    }

    const usize slash =
        path.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
    return slash == IndexNone ? path : path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
}

} // namespace

Result<void> FindRetargetSourcePose(const Skeleton& skeleton, const SkeletalMesh& mesh,
                                    StringView meshName, NamePool& names,
                                    RetargetSourcePose& out) noexcept {
    out.name = Name{};
    out.isNew = false;
    out.pose.Clear();
    if (auto read = ReadMeshPose(skeleton, mesh, out.pose); !read) {
        return read;
    }

    if (!NeedsSourcePose(skeleton, out.pose.View())) {
        return Result<void>::Success();
    }

    for (const NamedReferencePose& named : skeleton.retargetSources) {
        if (!named.name.IsNone() && IsSamePose(named.pose.View(), out.pose.View())) {
            out.name = named.name;
            return Result<void>::Success();
        }
    }

    auto name = MakePoseName(skeleton, meshName, names);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.name = name.Value();
    out.isNew = true;
    return Result<void>::Success();
}

Result<void> FindRetargetSourcePose(EditorPackageSet& set, const OpenedRetarget& assets,
                                    AssetId meshId, RetargetSourcePose& out) noexcept {
    const StringView name = AssetName(set, meshId);
    return ReadAsset<SkeletalMesh>(set, assets.targetMesh, [&](const SkeletalMesh& mesh) noexcept {
        return ReadAsset<Skeleton>(
            set, assets.targetSkeleton, [&](const Skeleton& skeleton) noexcept {
                return FindRetargetSourcePose(skeleton, mesh, name, *set.Registry().Names(), out);
            });
    });
}

Result<void> CheckSkeletonWritable(EditorPackageSet& set, AssetId skeleton,
                                   AssetDiagnostic* failure) noexcept {
    const EditorPackageInfo* info = set.Find(skeleton);
    if (info != nullptr && info->dirty) {
        Log::Error(LogClipRetarget,
                   "The target skeleton {} needs a new retarget pose but has unsaved edits",
                   skeleton);
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, skeleton);
    }

    auto writable = set.CheckWritable(skeleton, failure);
    if (!writable) {
        Log::Error(LogClipRetarget,
                   "The target skeleton {} needs a new retarget pose but cannot be saved: {}",
                   skeleton, ErrorCodeName(writable.Error()));
    }

    return writable;
}

Result<void> SaveRetargetSourcePose(EditorPackageSet& set, const AssetDatabaseLock& lock,
                                    const OpenedRetarget& assets, const RetargetSourcePose& added,
                                    AssetDiagnostic* failure) noexcept {
    const AssetId id = assets.targetSkeletonId;
    if (auto writable = CheckSkeletonWritable(set, id, failure); !writable) {
        return writable;
    }

    ObjectRegistry& registry = set.Registry();
    bool isAdded = false;
    auto step = EditAsset<Skeleton>(
        set, assets.targetSkeleton, [&](Skeleton& skeleton) noexcept -> Result<void> {
            NamedReferencePose pose(registry.ObjectAllocator());
            pose.name = added.name;
            if (auto copied = pose.pose.TryAppend(added.pose.View()); !copied) {
                return copied;
            }

            if (auto pushed = skeleton.retargetSources.TryPushBack(Move(pose)); !pushed) {
                return pushed;
            }

            isAdded = true;
            return ValidateSkeleton(skeleton, *registry.Names(), registry.ObjectAllocator());
        });
    if (step) {
        step = set.MarkDirty(id);
    }

    if (step) {
        step = set.Save(id, lock, EditorSaveOptions{}, nullptr, failure);
    }

    if (step) {
        return step;
    }

    Log::Error(LogClipRetarget, "Cannot add a retarget pose to the target skeleton {}: {}", id,
               ErrorCodeName(step.Error()));
    if (isAdded) {
        auto undone =
            EditAsset<Skeleton>(set, assets.targetSkeleton, [&](Skeleton& skeleton) noexcept {
                return skeleton.retargetSources.TryRemoveAt(skeleton.retargetSources.Size() - 1, 1);
            });
        if (undone) {
            undone = set.SetDirty(id, false);
        }

        if (!undone) {
            Log::Error(LogClipRetarget, "Cannot restore the target skeleton {}: {}", id,
                       ErrorCodeName(undone.Error()));
        }
    }

    return step;
}

} // namespace rocks::clip_retarget
