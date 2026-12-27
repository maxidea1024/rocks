#pragma once

#include "../../WorldIntegration/Tests/SkinnedMeshTestSupport.h"
#include "../Private/IkRigAnimationSettings.h"
#include "IkRigNodeTestScene.h"

#include <Base/InitializerList.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <Core/Diagnostics/SourceLocation.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <IkRigAnimation/IkRigComponent.generated.h>
#include <IkRigAnimation/IkRigComponent.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <stdio.h>

// IkRigComponent의 시험이 함께 쓰는 World다(Docs/Design/IkRig 5.5절).
namespace ik_rig_component_test {

using namespace rocks;
namespace mesh_fixture = rocks::test::skinned_mesh_component_tests_file;
using animation_graph_test::TableBuilder;
using ik_rig_node_test::NodeAssetGuid;
using ik_rig_node_test::ProbeMode;
using ik_rig_node_test::ProbeSolver;
using nodegraph::NodePropertyWriter;

inline constexpr double FrameSeconds = 1.0 / 8.0;
// 기록과 쓰이지 않은 목표를 보는 1초가 넘는 frame 수다.
inline constexpr int ExpiryFrames = 10;
inline constexpr AssetId GraphAsset{Guid{0x494b475200000000ull, 1}};
// 메시의 본은 root와 arm이고, arm은 root에서 이만큼 떨어져 있다.
inline constexpr Vec3d ReferenceArm(10.0, 0.0, 0.0);
inline constexpr uint32 ArmBone = 1;
inline constexpr double PlaceTolerance = 1.0e-3;

inline bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < PlaceTolerance;
}

// 시험이 쓰는 타입을 등록해 둔다.
struct RegisteredTypes {
    RegisteredTypes(TypeRegistry& types, Allocator& allocator) noexcept
        : modules(types, allocator),
          isReady(RegisterWorldIntegrationTypes(modules) && RegisterIkRigAnimationTypes(modules)) {
    }

    ~RegisteredTypes() {
        CHECK(modules.Unregister());
    }

    RegisteredTypes(const RegisteredTypes&) = delete;
    RegisteredTypes& operator=(const RegisteredTypes&) = delete;

    ModuleRegistration modules;
    bool isReady;
};

// 기준 pose를 IK Rig 노드로 고치는 그래프를 재생하는 메시들과 World다. rig의 목표는 arm의
// "hand"와 root의 "base"고, 솔버는 목표를 그대로 따른다.
struct ComponentScene {
    struct Options {
        WorldKind kind = WorldKind::Game;
        ProbeMode mode = ProbeMode::Reach;
        // 그래프를 후처리로 재생한다.
        bool isPostProcess = false;
        // 거짓이면 그래프에 IK Rig 노드가 없다.
        bool hasIkNode = true;
        // 있으면 World에 이 Subsystem도 둔다.
        WorldSubsystemType (*extraSubsystem)() noexcept = nullptr;
    };

    ComponentScene() noexcept : ComponentScene(Options{}) {
    }

    explicit ComponentScene(const Options& chosen) noexcept
        : assets(*this), settings(allocator, types), nodes(allocator), options(chosen) {
        const WorldSubsystemType subsystems[] = {
            LineBatchSubsystem::Type(), DebugTextSubsystem::Type(),
            options.extraSubsystem != nullptr ? options.extraSubsystem() : WorldSubsystemType{}};
        WorldDesc desc;
        desc.name = "IkRigComponent";
        desc.context = {0x494b5247434f4d50ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = options.kind;
        desc.objects.names = &assets.names;
        desc.subsystems =
            Span<const WorldSubsystemType>(subsystems, options.extraSubsystem != nullptr ? 3 : 2);
        ready = Step(registered.isReady) && Step(assets.ready) && Step(settings.ready) &&
                Step(RegisterIkRigAnimationSettings(*settings.context)) &&
                Step(settings.context->Sync()) && Step(RegisterBuiltInAnimationNodes(nodes)) &&
                Step(nodes.Register(IkRigAnimationNodeType(), ModuleLease()));
        auto made = ready ? UniquePtr<World>::TryMake(allocator, allocator, types, desc)
                          : Result<UniquePtr<World>>::Failure(ErrorCode::NotReady);
        ready = made && made.Value()->Initialize();
        if (made) {
            world = Move(made.Value());
        }

        ready = ready && (options.kind == WorldKind::Editor || world->BeginPlay());
        graph = MakeGraph();
        actor = ready ? AddActor() : ObjectHandle{};
        mesh = ready ? AddMesh(actor) : ObjectHandle{};
        ready = ready && graph && !mesh.IsNull();
    }

    ~ComponentScene() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        graph.Reset();
    }

    // 후처리 그래프에 꼭 하나 있어야 하는 노드다.
    static void AddInputPose(TableBuilder& t) noexcept {
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", "Pose").IsOk();
        });
    }

    ComponentScene(const ComponentScene&) = delete;
    ComponentScene& operator=(const ComponentScene&) = delete;

    Name N(StringView text) noexcept {
        return assets.Intern(text);
    }

    // --- 만들기 ---

    ObjectHandle AddActor() noexcept {
        const auto spawned = world->SpawnActor<Actor>();
        CHECK(spawned);
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // owner의 첫 메시는 root가 된다.
    ObjectHandle AddMesh(ObjectHandle owner) noexcept {
        const auto added = world->AddComponent<SkeletalMeshComponent>(owner);
        SoftObjectRef<SkinnedAsset> body(allocator);
        SoftObjectRef<AnimationGraph> reference(allocator);
        const auto loaded = assets.ReadWithLods(allocator, 1, 0, mesh_fixture::SkeletonAsset);
        const bool isReady =
            added && loaded && body.TryAssign(mesh_fixture::HeroAsset, {}) &&
            reference.TryAssign(GraphAsset, {}) &&
            With<SkeletalMeshComponent>(added.Value(),
                                        [&](SkeletalMeshComponent& c) noexcept {
                                            return c.SetSkinnedAsset(body) &&
                                                   c.ApplyLoadedSkinnedMesh(mesh_fixture::HeroAsset,
                                                                            loaded) &&
                                                   SetGraph(c, reference);
                                        }) &&
            With<Actor>(owner, [&](Actor& a) noexcept {
                return !a.RootComponent().IsNull() || a.SetRootComponent(added.Value());
            });
        CHECK(isReady);
        return isReady ? added.Value() : ObjectHandle{};
    }

    ObjectHandle AddRig(ObjectHandle owner) noexcept {
        const auto added = world->AddComponent<IkRigComponent>(owner);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    // --- 목표 ---

    template <class T, class Body>
    bool With(ObjectHandle object, Body&& body) noexcept {
        bool passed = false;
        const auto entered = world->With<T>(
            object, [&](T& value) noexcept { passed = static_cast<bool>(body(value)); });
        return entered.IsOk() && passed;
    }

    // name을 메시 기준의 position에 둔다. 회전은 그대로다.
    IkGoal GoalAt(StringView name, const Vec3d& position) noexcept {
        return ik_rig_node_test::GoalAt(N(name), position);
    }

    bool SetGoal(ObjectHandle rig, const IkGoal& goal) noexcept {
        return With<IkRigComponent>(rig,
                                    [&](IkRigComponent& c) noexcept { return c.SetGoal(goal); });
    }

    bool ClearGoal(ObjectHandle rig, StringView name) noexcept {
        const Name goal = N(name);
        return With<IkRigComponent>(rig,
                                    [&](IkRigComponent& c) noexcept { return c.ClearGoal(goal); });
    }

    void Target(ObjectHandle rig, ObjectHandle target) noexcept {
        CHECK(With<IkRigComponent>(rig, [&](IkRigComponent& c) noexcept {
            c.SetTargetMesh(WeakObjectRef<SkeletalMeshComponent>(target));
            return true;
        }));
    }

    bool DrawGoals(ObjectHandle rig, bool draws) noexcept {
        return With<IkRigComponent>(rig, [&](IkRigComponent& c) noexcept {
            c.SetDrawsGoals(draws);
            return true;
        });
    }

    // --- 보기 ---

    void Frame(int count = 1) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(world->Kind() == WorldKind::Editor ? world->UpdateEditorFrame(FrameSeconds)
                                                     : world->Tick(FrameSeconds));
        }
    }

    // bone만 물은 메시 기준의 자리다.
    Vec3 Ask(uint16 bone) noexcept {
        Transform3f at[1] = {Transform3f::Identity()};
        const uint16 bones[] = {bone};
        CHECK(With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
            return c.EvaluateAnimationBones(bones, at);
        }));
        return at[0].translation;
    }

    // arm의 월드 자리다.
    Vec3d Arm(ObjectHandle target) noexcept {
        Vec3d location;
        CHECK(With<SkeletalMeshComponent>(target, [&](SkeletalMeshComponent& c) noexcept {
            const auto at = c.BoneWorldTransform(ArmBone);
            location = at ? at.Value().translation : Vec3d::Zero();
            return at.IsOk();
        }));
        return location;
    }

    Vec3d Arm() noexcept {
        return Arm(mesh);
    }

    // 지금 그려지는 선이다. 다음 부름까지 유효하다.
    Span<const BatchedLine> Lines() noexcept {
        const DebugDrawView view;
        auto* const lines = world->GetSubsystem<LineBatchSubsystem>();
        lines->DrawSources(&view);
        return lines->SourceBatcher().Lines();
    }

    const DebugTextBatch& Texts() noexcept {
        const DebugDrawView view;
        auto* const texts = world->GetSubsystem<DebugTextSubsystem>();
        texts->DrawSources(&view);
        return texts->SourceBatch();
    }

    // text인 글자다. 없으면 nullptr이다.
    const DebugTextLabel* Label(StringView text) noexcept {
        const DebugTextBatch& batch = Texts();
        for (const DebugTextLabel& label : batch.Labels()) {
            if (batch.TextOf(label) == text) {
                return &label;
            }
        }

        return nullptr;
    }

    // World·에셋보다 먼저 만들고 나중에 없앤다.
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    // assets가 메시 객체를 만들기 전에 등록하고, 없앤 뒤에 해제한다.
    RegisteredTypes registered{types, allocator};
    mesh_fixture::SkinnedAssets assets;
    mesh_fixture::SettingsFixture settings;
    AnimationNodeRegistry nodes;
    Options options;
    SharedPtr<const AnimationGraphShared> graph;
    UniquePtr<World> world;
    ObjectHandle actor;
    ObjectHandle mesh;
    bool ready = false;

private:
    // 준비의 한 단계다. 실패한 단계의 줄이 로그에 남는다.
    template <class T>
    static bool Step(const T& done, SourceLocation where = SourceLocation::Current()) noexcept {
        if (!done) {
            printf("CHECK FAILED: scene step (%s:%u)\n", where.file, where.line);
        }

        return static_cast<bool>(done);
    }

    bool SetGraph(SkeletalMeshComponent& c,
                  const SoftObjectRef<AnimationGraph>& reference) noexcept {
        return options.isPostProcess ? c.SetPostProcessGraph(reference) &&
                                           c.ApplyLoadedPostProcessGraph(GraphAsset, graph)
                                     : c.SetAnimationGraph(reference) &&
                                           c.ApplyLoadedAnimationGraph(GraphAsset, graph);
    }

    SharedPtr<const AnimationNodeAsset> MakeRig() noexcept {
        Array<IkRigGoal> goals(allocator);
        for (const auto& [name, bone] : {GoalOnBone{"hand", "arm"}, GoalOnBone{"base", "root"}}) {
            IkRigGoal goal;
            goal.name = N(name);
            goal.bone = N(bone);
            CHECK(goals.TryPushBack(goal));
        }

        auto solver = ProbeSolver::Make(options.mode, allocator);
        CHECK(solver);
        IkRigTemplate::Solver entry;
        entry.solver = Move(solver.Value());
        Array<IkRigTemplate::Solver> solvers(allocator);
        CHECK(solvers.TryPushBack(Move(entry)));
        auto rig = IkRigTemplate::Make(goals.View(), Move(solvers), allocator);
        CHECK(rig);
        auto made = SharedPtr<IkRigNodeAsset>::TryMake(allocator, Move(rig.Value()));
        CHECK(made);
        return SharedPtr<const AnimationNodeAsset>(Move(made.Value()));
    }

    // 출력 <- IK Rig(기준 pose에서 시작)다.
    SharedPtr<const AnimationGraphShared> MakeGraph() noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        if (!made || !ready) {
            return {};
        }

        AnimationGraphShared& data = *made.Value();
        data.skeleton = mesh_fixture::SkeletonAsset;
        TableBuilder t(allocator);
        if (!options.hasIkNode) {
            (void)t.Pose(AnimationOutputNodeKey, {1});
            (void)t.Pose(AnimationReferencePoseNodeKey, {});
            return Link(data, t) ? SharedPtr<const AnimationGraphShared>(Move(made.Value()))
                                 : SharedPtr<const AnimationGraphShared>();
        }

        CHECK(data.nodeAssets.TryPushBack(MakeRig()));
        CHECK(t.tables.references.TryPushBack(
            AnimationReference{AnimationReferenceKind::NodeAsset, NodeAssetGuid(0)}));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (options.isPostProcess) {
            (void)t.Pose(IkRigNodeKey, {2}, {t.Constant(1.0f)});
        } else {
            (void)t.Pose(IkRigNodeKey, {}, {t.Constant(1.0f)});
        }

        t.Properties<AnimationIkRigProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("rig", NodeAssetGuid(0)) &&
                   writer.WriteBool("startsFromReferencePose", !options.isPostProcess);
        });
        if (options.isPostProcess) {
            AddInputPose(t);
        }

        return Link(data, t) ? SharedPtr<const AnimationGraphShared>(Move(made.Value()))
                             : SharedPtr<const AnimationGraphShared>();
    }

    bool Link(AnimationGraphShared& data, TableBuilder& t) noexcept {
        auto program = LinkAnimationProgram(t.tables, nodes, assets.names, allocator);
        CHECK(program);
        if (program) {
            data.program = Move(program.Value());
        }

        return program.IsOk();
    }

    struct GoalOnBone {
        StringView goal;
        StringView bone;
    };
};

} // namespace ik_rig_component_test
