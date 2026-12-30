#pragma once

#include "../Private/PoseRetargetAnimationSettings.h"
#include "../Private/PoseRetargetDebugSubsystem.h"
#include "RetargetNodeTestScene.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <AnimationGraph/Nodes/AnimationCurveModifyMode.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.h>
#include <IkRigAnimation/Tests/IkRigComponentTestScene.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.generated.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.h>
#include <PoseRetargetAnimation/PoseRetargetInput.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// World에서 다른 메시의 자세를 옮겨 받는 시험이 함께 쓰는 장면이다(Docs/Design/PoseRetarget
// 5.3·5.6절).
namespace pose_retarget_world_test {

using namespace ik_rig_component_test;
using pose_retarget_node_test::FollowLog;
using pose_retarget_node_test::FollowStep;

inline constexpr AssetId TargetGraphAsset{Guid{0x5052544700000000ull, 1}};

struct TargetOptions {
    // 대상의 그래프를 후처리로 재생한다. 그러면 본 그래프는 없다.
    bool isPostProcess = false;
    RetargetSourceMode sourceMode = RetargetSourceMode::ParentMesh;
    // 참이면 에셋에 켠 프로필 "Crouched"와 "Armed", 짝지은 사슬 "reach"가 있다.
    bool hasDetails = false;
};

// 원본은 IK 목표로 arm을 마음대로 움직이는 메시(ComponentScene)이고, 대상은 그 자세를
// FollowStep으로 받는 메시다. 대상을 먼저 만들므로 순서를 정하지 않으면 한 프레임 늦는다.
struct WorldScene : ComponentScene {
    explicit WorldScene(const TargetOptions& chosen = {}) noexcept
        : ComponentScene({.extraSubsystem = &PoseRetargetDebugSubsystem::Type}), log(allocator) {
        ready = ready && RegisterPoseRetargetAnimationTypes(registered.modules) &&
                RegisterPoseRetargetAnimationSettings(*settings.context) &&
                settings.context->Sync() &&
                nodes.Register(PoseRetargetAnimationNodeType(), ModuleLease()).IsOk();
        targetGraph = ready ? MakeTargetGraph(chosen) : SharedPtr<const AnimationGraphShared>();
        ready = ready && targetGraph;
        target = ready ? AddTarget(chosen) : ObjectHandle{};
        body = ready ? AddMesh(AddActor()) : ObjectHandle{};
        rig = ready ? AddRig(OwnerOf(body)) : ObjectHandle{};
        ready = ready && !target.IsNull() && !body.IsNull() && !rig.IsNull();
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        ObjectHandle owner;
        CHECK(With<SkeletalMeshComponent>(component, [&](SkeletalMeshComponent& c) noexcept {
            owner = c.GetOwner();
            return true;
        }));
        return owner;
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return With<SceneComponent>(child,
                                    [&](SceneComponent& c) noexcept { return c.AttachTo(parent); });
    }

    // 원본의 arm을 place에 두고 한 프레임 돈다.
    void MoveSource(const Vec3d& place) noexcept {
        CHECK(SetGoal(rig, GoalAt("hand", place)));
        Frame();
    }

    bool Follows(const Vec3d& place) noexcept {
        return IsNear(Arm(target), place + FollowStep::Shift);
    }

    bool IsReferencePose() noexcept {
        return IsNear(Arm(target), ReferenceArm);
    }

    // 후처리로 재생하면 본 그래프는 없다.
    ObjectHandle AddTarget(const TargetOptions& chosen) noexcept {
        const ObjectHandle owner = AddActor();
        const auto added = world->AddComponent<SkeletalMeshComponent>(owner);
        SoftObjectRef<SkinnedAsset> mesh(allocator);
        SoftObjectRef<AnimationGraph> reference(allocator);
        const auto loaded = assets.ReadWithLods(allocator, 1, 0, mesh_fixture::SkeletonAsset);
        const bool isMade =
            added && loaded && mesh.TryAssign(mesh_fixture::VillainAsset, {}) &&
            reference.TryAssign(TargetGraphAsset, {}) &&
            With<SkeletalMeshComponent>(
                added.Value(),
                [&](SkeletalMeshComponent& c) noexcept {
                    if (!c.SetSkinnedAsset(mesh) ||
                        !c.ApplyLoadedSkinnedMesh(mesh_fixture::VillainAsset, loaded)) {
                        return false;
                    }

                    return chosen.isPostProcess
                               ? c.SetPostProcessGraph(reference) &&
                                     c.ApplyLoadedPostProcessGraph(TargetGraphAsset, targetGraph)
                               : c.SetAnimationGraph(reference) &&
                                     c.ApplyLoadedAnimationGraph(TargetGraphAsset, targetGraph);
                }) &&
            With<Actor>(owner,
                        [&](Actor& a) noexcept { return a.SetRootComponent(added.Value()); });
        CHECK(isMade);
        return isMade ? added.Value() : ObjectHandle{};
    }

    // 커브 Smile을 SmileValue로 정한 기준 자세다.
    static void AddSmilingPose(TableBuilder& t) noexcept {
        const AnimationValueRef full = t.Constant(1.0f);
        const AnimationValueRef smile = t.Constant(SmileValue);
        (void)t.Pose(AnimationModifyCurvesNodeKey, {static_cast<uint32>(t.tables.poses.Size()) + 1},
                     {full, smile});
        t.Properties<AnimationModifyCurvesProperties>([](NodePropertyWriter& writer) noexcept {
            const StringView curves[] = {"Smile"};
            return writer.WriteEnum("mode", AnimationCurveModifyMode::Blend) &&
                   writer.WriteTextArray("curves", Span<const StringView>(curves));
        });
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
    }

    ObjectHandle AddRetarget(ObjectHandle owner) noexcept {
        const auto added = world->AddComponent<PoseRetargetComponent>(owner);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void Change(ObjectHandle retarget, Body&& change) noexcept {
        CHECK(world->With<PoseRetargetComponent>(retarget, change));
    }

    void SetSource(ObjectHandle retarget, ObjectHandle mesh) noexcept {
        Change(retarget, [&](PoseRetargetComponent& c) noexcept {
            c.SetSourceMesh(WeakObjectRef<SkeletalMeshComponent>(mesh));
        });
    }

    bool AddDetails(RetargetTemplate& retarget) noexcept {
        IkRigChain chain;
        chain.name = N("reach");
        chain.startBone = N("root");
        chain.endBone = N("arm");
        RetargetChainMap map;
        map.sourceChain = chain.name;
        map.targetChain = chain.name;
        return retarget.source.chains.TryPushBack(chain) &&
               retarget.target.chains.TryPushBack(chain) && retarget.chainMap.TryPushBack(map) &&
               retarget.profiles.TryPushBack(N("Crouched")) &&
               retarget.profiles.TryPushBack(N("Armed"));
    }

    // 콘솔에서 line을 부른 것과 같다.
    bool RunConsole(StringView line) noexcept {
        config::ConfigContext& context = *settings.context;
        if (!isStartupComplete) {
            isStartupComplete = context.CompleteStartup().IsOk();
        }

        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = isStartupComplete
                                  ? context.ExecuteConsoleLine(line, {})
                                  : Result<config::ConsoleLineResult>::Failure(ErrorCode::NotReady);
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               context.Sync().IsOk();
    }

    // 출력 <- Pose Retarget이다. 자기 자세를 고치면 그 입력은 AddSmilingPose다.
    // 후처리면 입력 자세와 섞되 리타깃만 보인다.
    SharedPtr<const AnimationGraphShared> MakeTargetGraph(const TargetOptions& chosen) noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        auto retarget = SharedPtr<RetargetTemplate>::TryMake(allocator, allocator);
        auto step = FollowStep::Make(log, allocator);
        if (!made || !retarget || !step || !retarget.Value()->name.TryAssign("HeroToGoblin") ||
            !retarget.Value()->steps.TryPushBack({.step = Move(step.Value())}) ||
            (chosen.hasDetails && !AddDetails(*retarget.Value()))) {
            return {};
        }

        auto asset = SharedPtr<PoseRetargetNodeAsset>::TryMake(
            allocator, ObjectHandle{}, SharedPtr<const RetargetTemplate>(Move(retarget.Value())),
            Array<PoseRetargetNodeAsset::GameValue>(allocator));
        AnimationGraphShared& data = *made.Value();
        data.skeleton = mesh_fixture::SkeletonAsset;
        TableBuilder t(allocator);
        if (!asset ||
            !data.nodeAssets.TryPushBack(
                SharedPtr<const AnimationNodeAsset>(Move(asset.Value()))) ||
            !t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::NodeAsset, NodeAssetGuid(0)})) {
            return {};
        }

        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (chosen.isPostProcess) {
            (void)t.Pose(AnimationTwoWayBlendNodeKey, {3, 2}, {t.Constant(0.0f)});
            AddInputPose(t);
        }

        const bool takesInput = chosen.sourceMode == RetargetSourceMode::InputPose;
        if (takesInput) {
            (void)t.Pose(PoseRetargetNodeKey, {static_cast<uint32>(t.tables.poses.Size()) + 1});
        } else {
            (void)t.Pose(PoseRetargetNodeKey, {});
        }

        t.Properties<AnimationPoseRetargetProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("retarget", NodeAssetGuid(0)) &&
                   writer.WriteEnum("sourceMode", chosen.sourceMode);
        });
        if (takesInput) {
            AddSmilingPose(t);
        }

        auto program = LinkAnimationProgram(t.tables, nodes, assets.names, allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        data.program = Move(program.Value());
        return SharedPtr<const AnimationGraphShared>(Move(made.Value()));
    }

    static constexpr float SmileValue = 0.75f;

    bool isStartupComplete = false;
    FollowLog log;
    SharedPtr<const AnimationGraphShared> targetGraph;
    ObjectHandle target;
    // 원본의 메시와 그것을 움직이는 목표다.
    ObjectHandle body;
    ObjectHandle rig;
};

inline constexpr Vec3d Places[] = {Vec3d(12.0, 5.0, 7.0), Vec3d(-3.0, 8.0, 2.0),
                                   Vec3d(4.0, 0.0, -6.0)};

inline constexpr TargetOptions GivenMesh{.sourceMode = RetargetSourceMode::GivenMesh};

// 대상의 Actor에 원본을 주는 컴포넌트가 있는 장면이다. 두 메시는 붙어 있지 않다.
struct GivenScene : WorldScene {
    explicit GivenScene(const TargetOptions& chosen = GivenMesh) noexcept : WorldScene(chosen) {
        retarget = ready ? AddRetarget(OwnerOf(target)) : ObjectHandle{};
        ready = ready && !retarget.IsNull();
        if (ready) {
            SetSource(retarget, body);
        }
    }

    bool Gives(ObjectHandle component, ObjectHandle mesh) noexcept {
        bool gives = false;
        CHECK(world->With<SkeletalMeshComponent>(
            mesh, [&](const SkeletalMeshComponent& toMesh) noexcept {
                Change(component, [&](PoseRetargetComponent& c) noexcept {
                    AnimationNodeInputs inputs;
                    c.ProvideAnimationInputs(toMesh, inputs);
                    gives = inputs.Find<PoseRetargetInput>() != nullptr;
                });
            }));
        return gives;
    }

    void Move(ObjectHandle mesh, const Vec3d& place) noexcept {
        CHECK(With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetWorldLocationAndRotation(place, Quatd::Identity());
        }));
    }

    // 대상이 mesh의 Tick을 기다리는지다.
    bool WaitsFor(ObjectHandle mesh) noexcept {
        return Waits(target, mesh);
    }

    // follower가 mesh의 Tick을 기다리는지다. 기다리면 거꾸로는 걸 수 없다.
    bool Waits(ObjectHandle follower, ObjectHandle mesh) noexcept {
        if (!world->AddTickPrerequisite({mesh}, {follower})) {
            return true;
        }

        CHECK(world->RemoveTickPrerequisite({mesh}, {follower}));
        return false;
    }

    ObjectHandle retarget;
};

} // namespace pose_retarget_world_test
