#include "StateTreeComponentAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <WorldBody/WorldBody.h>

// StateTreeComponent가 에셋을 로드해 돌리는 시험이다(Docs/Design/StateTree 12.7절, SR6c): 시작
// 미루기와 공유, 로드 실패, 매개변수, 연결 에셋, 바꾸기 표, 쿠킹 레벨.
namespace rocks::test {

namespace state_tree_component_asset_tests_file {

namespace {

using namespace gameplay_state_tree_test;

constexpr int32 GivenValue = 30;
constexpr Guid InstanceId{0x5354435900000001ull, 1};
constexpr ContextId SourceContext{0x5354435900000002ull, 1};

constexpr const char* WaitsInfo = "State Tree start of actor {Owner} waits for its assets";
constexpr const char* RequestWarning = "State Tree {Asset} could not be requested: {Error}";
constexpr const char* LoadWarning = "State Tree {Asset} failed to load: {Error}";
constexpr const char* SchemaError =
    "State Tree ({Asset}) can't run on actor {Owner} because its schema is not a component "
    "schema";
constexpr const char* MismatchWarning =
    "State Tree ({Asset}) parameter {Id} does not match the given parameters. The default value "
    "is used";
constexpr const char* TooManyError =
    "Actor {Owner} has {Count} linked state tree overrides; only the first {Limit} are loaded";

// 컴포넌트가 돌리는 template이다. 주소만 견준다.
const StateTreeTemplate* TreeOf(AssetBrainScene& scene) noexcept {
    auto tree = scene.world.Current().With<StateTreeComponent>(
        scene.brain, [](StateTreeComponent& component) noexcept { return component.Tree(); });
    return tree ? tree.Value().Get() : nullptr;
}

// 주인 Actor에서 컴포넌트를 찾아 scene이 보게 한다.
bool Watch(AssetBrainScene& scene, ObjectHandle level) noexcept {
    World& world = scene.world.Current();
    scene.actor = ObjectHandle();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto owner =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
        const ObjectHandle brain = world.FindComponent<StateTreeComponent>(actor);
        if (owner && owner.Value() == level && !brain.IsNull()) {
            scene.actor = actor;
            scene.brain = brain;
        }
    });
    return !scene.actor.IsNull();
}

// Caller를 돌리고 태그 Game.Mode.Fight를 Archer로 바꾸는 Actor 하나가 있는 레벨을 body로 만든다.
// 게임 World에서 만든 Actor는 저장 대상이 아니므로 따로 연 편집 World에서 만든다.
bool EncodeStored(AssetBrainScene& scene, LevelBodyEncodeResult& body) noexcept {
    Allocator& allocator = scene.world.allocator;
    TypeRegistry& types = scene.world.engine->Types();
    WorldDesc desc;
    desc.name = "Source";
    desc.context = SourceContext;
    desc.kind = WorldKind::Editor;
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made) {
        return false;
    }

    World& source = *made.Value();
    ObjectAccessScope access(source.Access());
    if (!source.Initialize()) {
        return false;
    }

    const auto encode = [&]() noexcept {
        auto level = source.CreateLevel("Stored");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto stored = source.SpawnActor<Actor>(params);
        if (!stored) {
            return false;
        }

        auto added = source.AddComponent<StateTreeComponent>(stored.Value());
        if (!added) {
            return false;
        }

        auto set = source.With<StateTreeComponent>(
            added.Value(), [&](StateTreeComponent& component) noexcept {
                StateTreeSoftReference caller(allocator);
                StateTreeSoftReference archer(allocator);
                return scene.Refer(CallerTree, caller) &&
                       scene.Refer(ArcherTree, archer, &GivenValue) &&
                       component.SetStateTreeReference(caller).IsOk() &&
                       component
                           .AddLinkedStateTreeOverride(scene.tags.Of("Game.Mode.Fight"), archer)
                           .IsOk();
            });
        return set && set.Value() &&
               EncodeLevelBody(allocator, source.Objects(), types, source.Access(), level.Value(),
                               LevelSaveConfig::Cooked, body)
                   .IsOk();
    };
    const bool encoded = encode();
    return source.Shutdown().IsOk() && encoded;
}

} // namespace

TEST(StateTreeComponentAsset_LoadsBeforeTheActorStarts) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree));
    CHECK(scene.Pending() && TreeOf(scene) == nullptr);
    const auto described = scene.world.Current().With<StateTreeComponent>(
        scene.brain, [](StateTreeComponent& component) noexcept {
            SystemAllocator allocator;
            String text(allocator);
            return component.DescribeLogic(text).IsOk() &&
                   text.View() == "Loading\nState tree: none\n";
        });
    CHECK(described && described.Value());
    REQUIRE(scene.world.engine->RunFrame() && scene.world.engine->RunFrame());
    CHECK(!scene.world.Playing(scene.actor) && !scene.Running());
    CHECK(scene.logs.Count(LogLevel::Info, WaitsInfo) == 0);
    REQUIRE(scene.Settle());
    CHECK(!scene.Pending() && scene.world.Playing(scene.actor));
    CHECK(scene.Running() && scene.PathIs("Root.Low"));
    const StateTreeTemplate* const shared = TreeOf(scene);
    REQUIRE(shared != nullptr);

    // 기다리는 동안 시작하라고 하면 로드가 끝날 때 시작한다. Actor가 시작할 때 다시 시작하지
    // 않는다. 같은 에셋이면 template도 같다.
    REQUIRE(scene.SpawnTree(GuardTree));
    scene.Start();
    CHECK(!scene.Running() && scene.logs.Count(LogLevel::Info, WaitsInfo) == 1);
    REQUIRE(scene.trees.cooked.Settle());
    CHECK(scene.Running() && !scene.world.Playing(scene.actor));
    CHECK(TreeOf(scene) == shared);
    const auto random = [&]() noexcept {
        auto seed = scene.world.Current().With<StateTreeComponent>(
            scene.brain, [](StateTreeComponent& component) noexcept {
                return component.InstanceData().ExecutionState().random.GetState().seed;
            });
        return seed ? seed.Value() : 0;
    };

    const uint64 seed = random();
    REQUIRE(scene.world.engine->RunFrame() && scene.world.engine->RunFrame());
    CHECK(scene.world.Playing(scene.actor) && scene.PathIs("Root.Low"));
    CHECK(random() == seed);

    // 멈추면 기다리던 시작도 그만둔다.
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        component.SetStartLogicAutomatically(false);
        return scene.Refer(CallerTree, reference) &&
               component.SetStateTreeReference(reference).IsOk();
    }));
    scene.Start();
    CHECK(scene.world.Current().With<StateTreeComponent>(
        scene.brain, [](StateTreeComponent& component) noexcept { component.StopLogic("test"); }));
    REQUIRE(scene.Settle());
    CHECK(!scene.Running() && TreeOf(scene) != nullptr);
}

TEST(StateTreeComponentAsset_LoadFails) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    struct Case {
        uint64 id;
        LogLevel level;
        const char* message;
    };

    const Case cases[] = {{MissingTree, LogLevel::Warning, RequestWarning},
                          {OtherAsset, LogLevel::Warning, LoadWarning},
                          {ForeignTree, LogLevel::Error, SchemaError}};
    for (const Case& item : cases) {
        REQUIRE(scene.SpawnTree(item.id));
        scene.Start();
        REQUIRE(scene.Settle());
        CHECK(scene.logs.Count(item.level, item.message) == 1);
        // tree 없이도 Actor는 시작한다.
        CHECK(scene.world.Playing(scene.actor) && !scene.Pending());
        CHECK(!scene.Running() && TreeOf(scene) == nullptr);
    }
}

TEST(StateTreeComponentAsset_Parameters) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree, &GivenValue) && scene.Settle());
    CHECK(scene.PathIs("Root.High"));
    CHECK(scene.On([](StateTreeComponent& component) noexcept {
        return state_tree_parameter_test::ValueOf(component.InstanceData().GlobalParameters()) ==
               GivenValue;
    }));

    // 고르지 않은 값은 에셋의 기본값이다.
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        if (!scene.Refer(GuardTree, reference, &GivenValue)) {
            return false;
        }

        reference.parameterOverrides.Empty();
        return component.SetStateTreeReference(reference).IsOk();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Low"));

    // 도는 중에는 바꾸지 못한다. 멈춘 뒤 바꾸면 새 값으로 돈다.
    CHECK(scene.world.Current().With<StateTreeComponent>(
        scene.brain, [&](StateTreeComponent& component) noexcept {
            StateTreeSoftReference reference(scene.world.allocator);
            CHECK(scene.Refer(GuardTree, reference, &GivenValue));
            CHECK(component.SetStateTreeReference(reference).Error() == ErrorCode::Busy);
            CHECK(component.Reference().parameterOverrides.IsEmpty());
            component.StopLogic("test");
            CHECK(component.SetStateTreeReference(reference));
            CHECK(component.IsLoadPending() && !component.Tree());
            component.StartLogic();
            CHECK(!component.IsRunning());
        }));
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.High"));
}

TEST(StateTreeComponentAsset_UnknownParameter) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        return scene.Refer(GuardTree, reference, &GivenValue) &&
               reference.parameterOverrides.TryPushBack(BagField(1)).IsOk() &&
               component.SetStateTreeReference(reference).IsOk();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.High"));
    CHECK(scene.logs.Count(LogLevel::Warning, MismatchWarning) == 1);
}

// 연결 상태의 에셋은 부르는 에셋과 함께 로드되고, 따로 돌리는 것과 template을 나눈다.
TEST(StateTreeComponentAsset_LinkedAssets) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle());
    CHECK(scene.PathIs("Root.Call.Root.Low"));
    const StateTreeTemplate* linked = nullptr;
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        const StateTreeInstanceData& data = component.InstanceData();
        linked = data.TemplateOf(data.ExecutionState().activeStates.TreeOf(2));
        return linked != nullptr;
    }));
    REQUIRE(scene.SpawnTree(GuardTree) && scene.Settle());
    CHECK(TreeOf(scene) == linked);
}

TEST(StateTreeComponentAsset_Overrides) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree));
    // 상태의 태그는 Game.Mode.Fight다. 위 태그로도 맞는다.
    REQUIRE(scene.Override("Other", GuardTree) && scene.Override("Game.Mode", ArcherTree));
    CHECK(scene.Pending());
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Bow.Low"));

    // 도는 중에 바꾸면 다음에 들어가는 상태부터 쓴다. 에셋이 같으면 다시 로드하지 않는다.
    REQUIRE(scene.Override("Game.Mode", ArcherTree, &GivenValue));
    CHECK(scene.On([](StateTreeComponent& component) noexcept {
        return component.LinkedStateTreeOverrides().Size() == 2;
    }));
    CHECK(!scene.Pending() && scene.Running());
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Bow.Low"));
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Bow.High"));

    // 로드하지 못한 항목의 상태는 선택되지 않는다. 자기 에셋으로 돌아가지 않는다.
    REQUIRE(scene.Override("Game.Mode", MissingTree) && scene.Settle());
    CHECK(scene.logs.Count(LogLevel::Warning, RequestWarning) == 1);
    scene.Start();
    CHECK(scene.PathIs("Root.Fallback"));

    // 항목을 빼면 자기 에셋이다.
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        auto absent = component.RemoveLinkedStateTreeOverride(scene.tags.Of("Game.Mode.Fight"));
        auto removed = component.RemoveLinkedStateTreeOverride(scene.tags.Of("Game.Mode"));
        return absent && !absent.Value() && removed && removed.Value() &&
               component.LinkedStateTreeOverrides().Size() == 1;
    }));
    REQUIRE(scene.Settle());
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Root.Low"));
}

TEST(StateTreeComponentAsset_OverrideLimit) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle());
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        Array<StateTreeSoftReferenceOverride> list(scene.world.allocator);
        for (uint32 index = 0; index <= ComponentStateTreeOverrideSlotCount; ++index) {
            StateTreeSoftReferenceOverride item(scene.world.allocator);
            item.stateTag = scene.tags.Of("Game.Mode");
            if (!scene.Refer(ArcherTree, item.reference) || !list.TryPushBack(Move(item))) {
                return false;
            }
        }

        CHECK(component.SetLinkedStateTreeOverrides(list.View()).Error() ==
              ErrorCode::CapacityExceeded);
        CHECK(component.LinkedStateTreeOverrides().IsEmpty() && !component.IsLoadPending());
        CHECK(list.TryPopBack());
        return component.SetLinkedStateTreeOverrides(list.View()).IsOk();
    }));
    REQUIRE(scene.Settle());
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Bow.Low"));
    CHECK(scene.logs.Count(LogLevel::Error, TooManyError) == 0);
}

// 코드가 template을 두면 에셋 참조와 그 요청을 버린다. 기다리는 컴포넌트를 없애도 된다.
TEST(StateTreeComponentAsset_SetStateTreeClearsTheReference) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree, &GivenValue) && scene.Settle());
    auto shared = scene.world.Current().With<StateTreeComponent>(
        scene.brain, [](StateTreeComponent& component) noexcept { return component.Tree(); });
    REQUIRE(shared && shared.Value());

    REQUIRE(scene.SpawnTree(CallerTree, &GivenValue));
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        component.StartLogic();
        CHECK(!component.IsRunning() && component.IsLoadPending());
        // 기다리던 시작은 바로 한다.
        CHECK(component.SetStateTree(shared.Value()));
        CHECK(component.Reference().asset.IsNull() && !component.IsLoadPending());
        return component.IsRunning();
    }));
    CHECK(scene.PathIs("Root.Low"));
    REQUIRE(scene.Settle());
    CHECK(TreeOf(scene) == shared.Value().Get() && scene.PathIs("Root.Low"));

    REQUIRE(scene.SpawnTree(CallerTree) && scene.Override("Other", ArcherTree));
    CHECK(scene.Waits(ComponentStateTreeAssetSlot));
    CHECK(scene.Waits(ComponentStateTreeOverrideSlotFirst));
    // 로드가 끝나기 전에 요청을 거둔다(frame은 에셋 manager를 돌리지 않는다).
    REQUIRE(scene.world.Current().DestroyActor(scene.actor) && scene.world.engine->RunFrame());
    CHECK(!scene.Waits(ComponentStateTreeAssetSlot));
    CHECK(!scene.Waits(ComponentStateTreeOverrideSlotFirst));
    REQUIRE(scene.Settle());
}

// 쿠킹한 레벨에 저장한 참조와 매개변수, 바꾸기 표가 돌아온다.
TEST(StateTreeComponentAsset_CookedLevel) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    World& world = scene.world.Current();
    Allocator& allocator = scene.world.allocator;
    TypeRegistry& types = world.Objects().Types();
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeStored(scene, body));
    auto stage = BeginLevelBody(
        allocator, world.Objects(), types, world.Access(), body.bytes.View(),
        WorldBodyTables{body.description.types.View(), body.description.subobjects.View()}, {});
    REQUIRE(stage && ValidateWorldBody(*stage.Value()));
    auto adopted = AdoptLevelBody(allocator, world, *stage.Value(),
                                  LevelAdoptOptions{InstanceId, AssetId{}, {}});
    REQUIRE(adopted);
    REQUIRE(Watch(scene, adopted.Value().level));
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Bow.High"));
}

} // namespace state_tree_component_asset_tests_file

} // namespace rocks::test
