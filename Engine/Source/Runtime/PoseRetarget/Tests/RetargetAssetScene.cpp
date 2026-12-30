#include "RetargetAssetScene.h"
#include "RetargetIkScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRigModule.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <Object/ConstructionContext.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/PoseRetargetModule.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/PoseRetargetTestFixtures.module.generated.h>

namespace rocks::retarget_test {

RetargetAssetScene::RetargetAssetScene(PackageKind kind) noexcept
    : env(&body.names), registry(*env.source), access(registry.OwnerAccess()) {
    if (!body.ready || !env.Ready() || !RegisterIkRigTypes(env.modules) ||
        !RegisterPoseRetargetTypes(env.modules) ||
        !generated::PoseRetargetTestFixtures::RegisterModuleTypes(env.modules) ||
        !MakePackages(kind)) {
        return;
    }

    const BodyShape from{.armDrop = 0.3};
    const BodyShape to{.size = 0.7f, .spineBones = 4};
    FillBody(body.source, from);
    FillBody(body.target, to);
    AddBodyChains(body, from, to);
    ready = true;
    FillRig(RetargetSide::Source);
    FillRig(RetargetSide::Target);
    AddLimbSolvers();
    SetRig(RetargetSide::Source, assets[SourcePackage]);
    SetRig(RetargetSide::Target, assets[TargetPackage]);
    ready = ready && body.ready && body.source.ready && body.target.ready &&
            Retarget().chainMap.TryAppend(body.retarget->chainMap.View()).IsOk();
}

bool RetargetAssetScene::MakePackages(PackageKind kind) noexcept {
    for (usize index = 0; index < PackageCount; ++index) {
        ConstructionContext transaction(registry, access);
        auto package = NewPackage(transaction, asset_test::FixedId(AssetNumber + index), kind);
        if (!package) {
            return false;
        }

        const TypeId type = index == RetargetPackage ? GeneratedType<PoseRetarget>::Id()
                                                     : GeneratedType<IkRig>::Id();
        auto asset = NewRepresentativeAsset(transaction, package.Value(), type);
        if (!asset) {
            return false;
        }

        auto root = transaction.Commit();
        if (!root) {
            return false;
        }

        packages[index] = Move(root.Value());
        assets[index] = asset.Value();
    }

    return true;
}

void RetargetAssetScene::FillRig(RetargetSide side) noexcept {
    const RetargetRig& from = body.Rig(side);
    IkRig& rig = Rig(side);
    rig.pelvisBone = from.pelvisBone;
    rig.rootBone = from.rootBone;
    ready = ready && rig.chains.TryAppend(from.chains.View()).IsOk();
}

void RetargetAssetScene::AddLimbSolvers() noexcept {
    IkRig& rig = Rig(RetargetSide::Target);
    for (const Limb& limb : Limbs) {
        IkRigGoal goal;
        goal.name = Intern(limb.chain);
        goal.bone = Intern(limb.end);
        ready = ready && rig.goals.TryPushBack(goal).IsOk();
        for (IkRigChain& chain : rig.chains) {
            chain.goal = chain.name == goal.name ? goal.name : chain.goal;
        }

        const ObjectHandle made = asset_test::Make<LimbIkSolverDefinition>(
            registry, GeneratedType<LimbIkSolverDefinition>::Id(), assets[TargetPackage],
            limb.chain);
        auto* const solver = asset_test::Pointer<LimbIkSolverDefinition>(registry, made);
        ready = ready && solver != nullptr;
        if (!ready) {
            return;
        }

        solver->settings.startBone = Intern(limb.start);
        solver->settings.endBone = goal.bone;
        solver->settings.goal = goal.name;
        ready = asset_test::WithBorrow<IkRig>(
            registry, assets[TargetPackage], [&](IkRig& data) noexcept {
                return registry.AddReference(access, assets[TargetPackage], data.solvers, made)
                    .IsOk();
            });
    }
}

void RetargetAssetScene::AddStepHandle(ObjectHandle handle) noexcept {
    const ObjectHandle owner = assets[RetargetPackage];
    ready = ready &&
            asset_test::WithBorrow<PoseRetarget>(registry, owner, [&](PoseRetarget& data) noexcept {
                return registry.AddReference(access, owner, data.steps, handle).IsOk();
            });
}

void RetargetAssetScene::AddGoalStepHandle(uint32 step, ObjectHandle handle) noexcept {
    const ObjectHandle owner = StepHandle(step);
    ready =
        ready && asset_test::WithBorrow<IkRetargetStepDefinition>(
                     registry, owner, [&](IkRetargetStepDefinition& data) noexcept {
                         return registry.AddReference(access, owner, data.goalSteps, handle).IsOk();
                     });
}

void RetargetAssetScene::SetRig(RetargetSide side, ObjectHandle rig) noexcept {
    PoseRetarget& retarget = Retarget();
    Link<PoseRetarget>(assets[RetargetPackage],
                       side == RetargetSide::Source ? retarget.sourceRig : retarget.targetRig, rig);
}

void RetargetAssetScene::AddPose(RetargetSide side, StringView name, StringView bone,
                                 float pelvisHeight) noexcept {
    RetargetPose pose(env.allocator);
    pose.name = Intern(name);
    pose.pelvisOffset.z = pelvisHeight;
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.4);
    ready = ready && pose.rotations.TryPushBack({Intern(bone), turn}).IsOk();
    Array<RetargetPose>& poses =
        side == RetargetSide::Source ? Retarget().sourcePoses : Retarget().targetPoses;
    ready = ready && poses.TryPushBack(Move(pose)).IsOk();
}

Array<PoseRetargetIssue> RetargetAssetScene::Issues() noexcept {
    Array<PoseRetargetIssue> issues(env.allocator);
    ready = ready && ValidatePoseRetarget(registry, access, assets[RetargetPackage], issues).IsOk();
    return issues;
}

SharedPtr<const RetargetTemplate> RetargetAssetScene::Build() noexcept {
    auto made = BuildRetargetTemplate(registry, access, assets[RetargetPackage], env.allocator);
    return made ? Move(made.Value()) : SharedPtr<const RetargetTemplate>();
}

SharedPtr<const RetargetBinding>
RetargetAssetScene::BindTo(const SharedPtr<const RetargetTemplate>& made) noexcept {
    auto bound = BindRetarget(made, {body.source.Input(), body.target.Input()}, env.allocator);
    return bound ? Move(bound.Value()) : SharedPtr<const RetargetBinding>();
}

} // namespace rocks::retarget_test
