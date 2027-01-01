#include "ExpandedLevelTestSupport.h"
#include "TryoutSessionTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>

// 레벨에 놓은 prefab이 있는 레벨의 Tryout 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.16절): 편집 중인 prefab으로 펼침, 편집 World가 그대로임, 패키지가 없거나 이름 pool이 다른
// 세션. 펼친 것이 쿠킹과 같은지는 PrefabCookedSupplyTests가 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace tryout_placed_prefab_tests_file {

using namespace rocks::expanded_level_test;
using namespace rocks::tryout_session_test;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;

namespace {

// 배치가 있는 레벨을 안에 굽는 바깥 레벨이다.
constexpr uint64 OuterLevelId = 5883;
constexpr StringView OuterLevelPath = "/Game/Maps/Outer";

// 배치를 펼친 편집 레벨과 그 Tryout 세션이다.
struct PlacedTryout {
    explicit PlacedTryout(AssetEnv& env) noexcept
        : editor(env), body(env.allocator), session(env.allocator), env(env) {
    }

    ~PlacedTryout() {
        if (session.State() == TryoutState::Running) {
            session.RequestStop();
            CHECK(session.Step());
        }
    }

    // 레벨을 열고 셸처럼 뜬다.
    bool Encode() noexcept {
        if (!group.held || !editor.Start(env) || !editor.levels->Open(FixedId(GroupLevelId))) {
            return false;
        }

        World& world = *editor.levels->GetWorld();
        return SyncLevelsForTryout(world) &&
               EncodeLevelForTryout(env.allocator, world, editor.levels->Level(), body,
                                    &editor.group.base.hooks);
    }

    Result<void> Play(EditorPackageSet* packages, NamePool* names) noexcept {
        static const WorldSubsystemType types[] = {PrefabSubsystem::Type()};
        TryoutStartArgs args = SessionArgs(1);
        args.game.worldSubsystems = types;
        args.packages = packages;
        args.names = names;
        return session.Start(Move(args), Move(body));
    }

    EditorPackageSet& Packages() noexcept {
        return editor.group.base.session.Packages();
    }

    EngineGroupHold group;
    ExpandedScene editor;
    TryoutLevelBody body;
    TryoutSession session;
    AssetEnv& env;
};

// actor root의 월드 x다. 배치의 자리는 앵커에 있어 상대 Transform에는 나타나지 않는다.
double RootX(World& world, ObjectHandle actor) noexcept {
    double x = 0.0;
    CHECK(world.With<SubobjectActor>(actor, [&](SubobjectActor& value) noexcept {
        CHECK(world.With<SceneComponent>(value.Root(), [&x](SceneComponent& root) noexcept {
            auto at = root.TryWorldTransform();
            CHECK(at);
            x = at ? at.Value().translation.x : 0.0;
        }));
    }));
    return x;
}

// 빈 레벨을 만들어 저장하고 닫는다.
bool MakeOuterLevel(AssetEnv& env, ExpandedScene& scene) noexcept {
    auto& session = scene.group.base.session;
    auto path = ParseLogicalPath(env.allocator, OuterLevelPath);
    auto scope = session.BeginWrite();
    return path && scope &&
           NewLevelAsset(env.allocator, session.Packages(), env.types, path.Value(),
                         FixedId(OuterLevelId)) &&
           session.Packages().Save(FixedId(OuterLevelId), scope.Value().Lock(),
                                   EditorSaveOptions{}) &&
           session.Packages().Close(FixedId(OuterLevelId));
}

} // namespace

TEST(TryoutPlacedPrefab_ExpandsEditedPrefab) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlacedTryout scene(env);
    REQUIRE(scene.Encode());
    REQUIRE(scene.body.placedSources.Size() == 1);
    CHECK(scene.body.placedSources[0] == FixedId(GroupPrefabId));
    World& edit = *scene.editor.levels->GetWorld();
    const ObjectHandle edited = scene.editor.Expanded();
    REQUIRE(!edited.IsNull());
    const Guid entity = edit.GetEntityId(edited);

    REQUIRE(scene.Play(&scene.Packages(), &env.names));
    World* game = scene.session.GetEngine()->WorldAt(0);
    REQUIRE(game != nullptr);
    const auto* prefabs = game->GetSubsystem<PrefabSubsystem>();
    REQUIRE(prefabs != nullptr && prefabs->Prefabs() != nullptr);
    CHECK(prefabs->Prefabs()->Configuration() == ClassDefaultsConfiguration::Cooked);
    CHECK(prefabs->Prefabs()->InstanceCount() == 1);
    const ObjectHandle placed = ExpandedIn(*game);
    REQUIRE(!placed.IsNull());
    CHECK(RootX(*game, placed) == GroupPlaceX);
    CHECK(game->GetEntityId(placed) == entity);
    REQUIRE(scene.session.Step());

    // 편집 World와 그 레벨은 그대로다.
    const auto* editPrefabs = edit.GetSubsystem<PrefabSubsystem>();
    REQUIRE(editPrefabs != nullptr && editPrefabs->Prefabs() != nullptr);
    CHECK(editPrefabs->Prefabs()->Configuration() == ClassDefaultsConfiguration::Editor);
    CHECK(editPrefabs->Prefabs()->InstanceCount() == 1);
    CHECK(scene.editor.Expanded() == edited);
    CHECK(!scene.editor.levels->IsDirty());

    scene.session.RequestStop();
    REQUIRE(scene.session.Step());
    CHECK(scene.session.State() == TryoutState::Stopped);
    CHECK(scene.editor.Expanded() == edited);
    CHECK(!scene.editor.levels->IsDirty());
}

// 안에 구운 레벨의 배치가 펼치는 prefab도 목록에 든다.
TEST(TryoutPlacedPrefab_ListsPrefabsOfEmbeddedLevels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExpandedScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(MakeOuterLevel(env, scene));
    REQUIRE(scene.levels->Open(FixedId(OuterLevelId)));
    World& world = *scene.levels->GetWorld();
    const ObjectHandle level = scene.levels->Level();
    REQUIRE(world.With<WorldSettings>(
        world.LevelWorldSettings(level),
        [](WorldSettings& value) noexcept { value.streaming.enabled = true; }));
    SpawnParams params;
    params.level = level;
    auto instance = world.SpawnActor<LevelInstanceActor>(params);
    REQUIRE(instance);
    REQUIRE(
        world.With<LevelInstanceActor>(instance.Value(), [](LevelInstanceActor& value) noexcept {
            CHECK(value.level.TryAssign(FixedId(GroupLevelId), StringView()));
        }));

    const AssetTypeHookTable& hooks = scene.group.base.hooks;
    TryoutLevelBody body(env.allocator);
    REQUIRE(SyncLevelsForTryout(world));
    REQUIRE(EncodeLevelForTryout(env.allocator, world, level, body, &hooks));
    CHECK(body.placedSources.IsEmpty());
    REQUIRE(EncodeLevelStreamingForTryout(env.allocator, world, level, hooks,
                                          scene.group.base.session.Packages(), body));
    CHECK(body.streaming.embeddedInstances.Size() == 1);
    REQUIRE(body.placedSources.Size() == 1);
    CHECK(body.placedSources[0] == FixedId(GroupPrefabId));
}

// 패키지를 주지 않은 세션은 배치를 펼치지 않고 레벨을 연다.
TEST(TryoutPlacedPrefab_WithoutPackagesStaysFolded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlacedTryout scene(env);
    REQUIRE(scene.Encode());
    REQUIRE(scene.Play(nullptr, &env.names));
    World* game = scene.session.GetEngine()->WorldAt(0);
    REQUIRE(game != nullptr);
    CHECK(ExpandedIn(*game).IsNull());
    CHECK(scene.session.Step());
}

// prefab의 이름 값은 패키지 pool의 것이므로, 자기 pool을 연 Engine에는 대지 않고 시작을 거부한다.
TEST(TryoutPlacedPrefab_OtherNamePoolFailsTheStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlacedTryout scene(env);
    REQUIRE(scene.Encode());
    CHECK(!scene.Play(&scene.Packages(), nullptr));
    CHECK(scene.session.State() == TryoutState::Failed);
    CHECK(scene.session.GetEngine() == nullptr);
    CHECK(!scene.editor.Expanded().IsNull());
}

} // namespace tryout_placed_prefab_tests_file

#endif
