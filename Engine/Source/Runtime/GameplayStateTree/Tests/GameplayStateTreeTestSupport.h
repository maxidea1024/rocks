#pragma once

#include <StateTree/Tests/StateTreeCompileMessages.h>
#include <StateTree/Tests/StateTreeNodeTestSupport.h>

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.h>
#include <GameplayStateTree/StateTreeComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayStateTreeTestFixtures/TestAiCondition.generated.h>
#include <GameplayStateTreeTestFixtures/TestAiCondition.h>
#include <GameplayStateTreeTestFixtures/TestAiTask.generated.h>
#include <GameplayStateTreeTestFixtures/TestAiTask.h>
#include <GameplayStateTreeTestFixtures/TestWorldTask.generated.h>
#include <GameplayStateTreeTestFixtures/TestWorldTask.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// GameplayStateTree 시험 공용 도움이다(Docs/Design/StateTree 12장, SR6a): Actor를 만들고 조종하는
// World(GameWorld), 컴포넌트 스키마를 단 tree(ActorTree), 그 tree를 Actor로 돌리는 실행(ActorRun).
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

} // namespace rocks::test

namespace rocks::gameplay_state_tree_test {

using namespace state_tree_node_test;
using gameplay_state_tree_fixture::TestAiCondition;
using gameplay_state_tree_fixture::TestAiTask;
using gameplay_state_tree_fixture::TestWorldTask;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::TestDataCallback;
using state_tree_fixture::TestExternalDataTask;

inline constexpr double FrameSeconds = 1.0 / 60.0;

// World·Gameplay·GameplayStateTree와 fixture 형식을 등록한다(StateTree 시험 환경에 더한다).
bool RegisterActorTreeTypes(ModuleRegistration& modules) noexcept;

// 고정 delta로 도는 게임 World 하나다.
struct GameWorld {
    GameWorld() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    ~GameWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return false;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        config.client = client.Get();
        return engine->Initialize(config).IsOk();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        auto spawned = Current().SpawnActor<T>();
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // at에 놓인 root SceneComponent가 있는 Actor다.
    ObjectHandle SpawnAt(const Vec3d& at) noexcept {
        const ObjectHandle actor = Spawn<Actor>();
        auto root = Current().AddComponent<SceneComponent>(actor);
        if (!root) {
            return {};
        }

        auto placed =
            Current().With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(at).IsOk();
            });
        auto rooted = Current().With<Actor>(actor, [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value()).IsOk();
        });
        return placed && placed.Value() && rooted && rooted.Value() ? actor : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = Current().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // pawn을 조종하는 AI Controller다(pawn이 비면 조종하지 않는다).
    template <class T = AiController>
    ObjectHandle SpawnController(ObjectHandle pawn) noexcept {
        const ObjectHandle controller = Spawn<T>();
        if (controller.IsNull() || pawn.IsNull()) {
            return controller;
        }

        auto possessed = Current().With<Controller>(
            controller, [&](Controller& value) noexcept { return value.Possess(pawn); });
        return possessed ? controller : ObjectHandle{};
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 컴포넌트 스키마를 단 tree다. 상태 Root 하나가 있다. schemaType이 비면 모든 노드를 받고 문맥
// data가 없는 시험 스키마 그대로다.
struct ActorTree : ExecScene {
    explicit ActorTree(TypeId schemaType, PackageKind kind = PackageKind::Editor) noexcept
        : ExecScene(1, kind) {
        ready = scene.registered && RegisterActorTreeTypes(scene.env.modules) &&
                (schemaType == TypeId{} || UseSchema(schemaType));
        root = Root("Root");
        ready = ready && !root.IsNull();
    }

    bool UseSchema(TypeId schemaType) noexcept {
        schema = asset_test::Make<StateTreeComponentSchema>(scene.registry, schemaType, tree,
                                                            "ActorSchema");
        return !schema.IsNull() &&
               asset_test::WithBorrow<StateTree>(
                   scene.registry, tree, [&](StateTree& data) noexcept {
                       return scene.registry.SetReference(scene.access, tree, data.schema, schema)
                           .IsOk();
                   });
    }

    StateTreeComponentSchema& Schema() noexcept {
        return *Get<StateTreeComponentSchema>(schema);
    }

    StateTreeAiComponentSchema& AiSchema() noexcept {
        return *Get<StateTreeAiComponentSchema>(schema);
    }

    // Root에 노드 T인 task를 더한다.
    template <class T>
    T* AddTask(StringView name) noexcept {
        const ObjectHandle task = scene.Node<T>(tree, name);
        return scene.AddTask(root, task) ? Get<T>(task) : nullptr;
    }

    ObjectHandle schema;
    ObjectHandle root;
    bool ready = false;
};

// owner에서 도는 실행 하나다. ai는 그 판단의 AI Controller다.
struct ActorRun {
    ActorRun(SharedPtr<const StateTreeTemplate> templ, GameWorld& game, ObjectHandle owner,
             ObjectHandle ai) noexcept
        : access(game.Current(), owner), actor(access, ai), run(Move(templ), game.allocator) {
    }

    bool Apply(bool logErrors = true) noexcept {
        return run.ready && actor.Apply(run.context, logErrors);
    }

    StateTreeRunStatus Start() noexcept {
        return Apply() ? run.context.Start() : StateTreeRunStatus::Failed;
    }

    ObjectHandle Context(StringView name) const noexcept {
        return run.context.ContextDataByName(name).Handle();
    }

    StateTreeWorldAccess access;
    StateTreeActorContext actor;
    ExecRun run;
};

} // namespace rocks::gameplay_state_tree_test
