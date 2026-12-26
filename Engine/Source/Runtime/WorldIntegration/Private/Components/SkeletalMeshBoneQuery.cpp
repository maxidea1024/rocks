#include "SkeletalMeshBoneQuery.h"

#include "SkeletalMeshAnimationCompositions.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/Pose.h>
#include <Core/Move.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 필요한 본만 계산하는 질의다(Docs/Design/AnimationComposition 8.4절).
namespace rocks {

namespace skeletal_mesh_bone_query {

bool IsSameList(Span<const uint16> left, Span<const uint16> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace skeletal_mesh_bone_query

SkeletalMeshBoneQuery::SkeletalMeshBoneQuery(Allocator& allocator) noexcept
    : bones(allocator), required(allocator), local(allocator), component(allocator),
      curves(allocator) {
}

Result<void> SkeletalMeshBoneQuery::Prepare(const SkinnedMeshShared& mesh,
                                            Span<const uint16> boneList) noexcept {
    if (meshGeneration == mesh.generation &&
        skeletal_mesh_bone_query::IsSameList(bones.View(), boneList)) {
        return Result<void>::Success();
    }

    meshGeneration = 0;
    if (auto built = BuildBoneChains(mesh.bones, boneList, required); !built) {
        return built;
    }

    bones.Clear();
    if (auto copied = bones.TryAppend(boneList); !copied) {
        return copied;
    }

    if (auto sized = local.TryResize(mesh.bones.BoneCount()); !sized) {
        return sized;
    }

    if (auto sized = component.TryResize(mesh.bones.BoneCount()); !sized) {
        return sized;
    }

    meshGeneration = mesh.generation;
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::EvaluateAnimationBones(Span<const uint16> bones,
                                                           Span<Transform3f> out) noexcept {
    if (bones.Size() != out.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!enableAnimation_ || !LeaderPoseComponent().IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!boneQuery_) {
        Allocator& allocator = clipLocal_.GetAllocator();
        auto made = UniquePtr<SkeletalMeshBoneQuery>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        boneQuery_ = Move(made.Value());
    }

    SkeletalMeshBoneQuery& query = *boneQuery_;
    if (auto prepared = query.Prepare(*mesh, bones); !prepared) {
        return prepared;
    }

    // 관성 블렌드를 뺀 목표 자세를 준다. 재생이 없으면 단일 클립이나 참조 pose가 목표다(7.4절).
    const bool hasCompositions = animationCompositions_ && !animationCompositions_->IsIdle();
    const bool playsGraph = IsAnimationGraphPlaying();
    const bool runsPostProcess = RunsPostProcess();
    if (forceRefPose_ ||
        (!hasClipBinding_ && !hasCompositions && !playsGraph && !runsPostProcess)) {
        for (usize index = 0; index < bones.Size(); ++index) {
            out[index] = mesh->bones.ReferenceComponent()[bones[index]];
        }

        return Result<void>::Success();
    }

    // 단일 클립의 커브는 쓰지 않는다.
    constexpr bool UsesBaseCurves = false;
    constexpr bool IsQuery = true;
    auto evaluated = playsGraph
                         ? EvaluateAnimationGraph(*mesh, query.required, IsQuery,
                                                  query.local.View(), query.curves)
                         : EvaluateLocalPose(*mesh, query.required, query.local.View(),
                                             query.component.View(), query.curves, UsesBaseCurves);
    if (evaluated && runsPostProcess) {
        evaluated = QueryPostProcess(*mesh, query.required, query.local.View(), query.curves);
    }

    if (!evaluated) {
        return evaluated;
    }

    FillComponentSpace(mesh->bones, query.local.View(), query.required.Component(),
                       query.component.View());
    for (usize index = 0; index < bones.Size(); ++index) {
        out[index] = query.component[bones[index]];
    }

    return Result<void>::Success();
}

} // namespace rocks
