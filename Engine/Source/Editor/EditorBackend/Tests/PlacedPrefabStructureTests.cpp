#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefabListing.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/Event.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>

// 놓은 prefab 인스턴스의 구조 편집, 이름과 폴더, 저장을 막은 자리의 시험이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "E3", "이름과 폴더(E10)").
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_structure_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::ActorFolders;
using editor::ActorFolderTarget;
using editor::CheckComponentDuplicate;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::ComponentDuplicateRefusal;
using editor::EditorLevelSession;
using editor::FindPlacedPrefab;
using editor::PlacedPrefabIssue;
using editor::PlacePrefabsRecorded;
using editor::ReadPlacedPrefabLabel;
using editor::SetPlacedPrefabLabelRecorded;
using editor::TransactionScope;
using world_fixture::PrefabEventComponent;

namespace {

struct StructureScene : EditScene {
    using EditScene::EditScene;

    EditorLevelSession& Levels() noexcept {
        return *expanded.levels;
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.document = Levels().Document()->Id();
        return header;
    }

    ActorFolderTarget Folders() noexcept {
        ActorFolderTarget target;
        target.allocator = &env.allocator;
        target.world = &GetWorld();
        target.document = Levels().Document();
        target.commands = &Levels().Commands();
        target.structure = &Levels().StructureCommands();
        target.level = Level();
        return target;
    }

    CommandResult Add(ObjectHandle actor, TypeId type) noexcept {
        return Levels().StructureCommands().AddComponent(Header(), actor, type, false);
    }

    usize ComponentCount(ObjectHandle actor) noexcept {
        auto count = GetWorld().With<Actor>(
            actor, [](Actor& value) noexcept { return value.Components().Size(); });
        return count ? count.Value() : 0;
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = GetWorld().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = GetWorld().With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnPlain() noexcept {
        SpawnParams params;
        params.level = Level();
        auto spawned = GetWorld().SpawnActor<SubobjectActor>(params);
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    Guid Key() noexcept {
        return FindPlacedPrefab(GetWorld(), expanded.Expanded()).key;
    }

    Guid Folder() noexcept {
        return ActorFolders::FolderOf(GetWorld(), expanded.Expanded());
    }

    String Label() noexcept {
        String label(env.allocator);
        CHECK(ReadPlacedPrefabLabel(GetWorld(), Key(), label));
        return label;
    }

    bool Reopen() noexcept {
        return expanded.SaveSettled() && Levels().Close(true) &&
               Levels().Open(FixedId(GroupLevelId)).IsOk() && PlacedCount() > 0;
    }
};

} // namespace

// 더한 컴포넌트는 undo와 redo를 따르고 저장해도 남는다.
TEST(PlacedPrefabStructure_AddedComponentIsSaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle actor = scene.expanded.Expanded();
    const usize before = scene.ComponentCount(actor);
    const CommandResult added = scene.Add(actor, GeneratedType<SceneComponent>::Id());
    REQUIRE(added.IsSuccess());
    CHECK(scene.ComponentCount(actor) == before + 1);
    REQUIRE(scene.GetWorld().Settle());
    REQUIRE(scene.History().Undo());
    CHECK(!scene.IsAlive(added.created));
    REQUIRE(scene.History().Redo());
    CHECK(scene.IsAlive(added.created));

    REQUIRE(scene.Reopen());
    CHECK(scene.ComponentCount(scene.expanded.Expanded()) == before + 1);
}

// 원형이 준 컴포넌트를 지우면 저장에도 없다. undo하면 같은 handle로 돌아온다. 클래스가 선언한
// 컴포넌트는 지우지 못한다.
TEST(PlacedPrefabStructure_RemovedComponentIsSaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    World& world = scene.GetWorld();
    Guid key;
    const PrefabPlace place[] = {PlaceAt(PairPrefabId, 50.0)};
    {
        TransactionScope scope(scene.History(), "Place");
        REQUIRE(PlacePrefabsRecorded(scene.History(), world, scene.Level(), place,
                                     Span<Guid>(&key, 1)));
    }

    Array<ObjectHandle> actors = scene.ActorsOf(key);
    REQUIRE(actors.Size() == 2);
    const usize before = scene.ComponentCount(actors[0]);
    ObjectHandle probe;
    REQUIRE(world.With<Actor>(actors[0], [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (world.With<ReferenceProbeComponent>(component,
                                                    [](ReferenceProbeComponent&) noexcept {})) {
                probe = component;
            }
        }
    }));
    REQUIRE(!probe.IsNull());
    editor::WorldCommands& commands = scene.Levels().StructureCommands();
    const ObjectHandle removed[] = {probe};
    REQUIRE(commands.DestroyObjects(scene.Header(), removed).IsSuccess());
    CHECK(scene.ComponentCount(actors[0]) == before - 1);
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(probe) && scene.Pointed(probe) == actors[1]);
    REQUIRE(scene.History().Redo());

    const ObjectHandle declared[] = {scene.RootOf(actors[0])};
    CHECK(!commands.DestroyObjects(scene.Header(), declared).IsSuccess());

    REQUIRE(scene.Reopen());
    actors = scene.ActorsOf(key);
    REQUIRE(actors.Size() == 2);
    CHECK(scene.ComponentCount(actors[0]) + scene.ComponentCount(actors[1]) == 2 * before - 1);
}

// 더한 컴포넌트를 지웠다가 undo로 되살린 뒤 다른 것을 지워 회수가 돌아도, 되살린 것은 남고
// 저장된다.
TEST(PlacedPrefabStructure_RevivedComponentSurvivesCollection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.expanded.Expanded();
    const usize before = scene.ComponentCount(actor);
    const CommandResult kept = scene.Add(actor, GeneratedType<SceneComponent>::Id());
    const CommandResult other = scene.Add(actor, GeneratedType<SceneComponent>::Id());
    REQUIRE(kept.IsSuccess() && other.IsSuccess());

    editor::WorldCommands& commands = scene.Levels().StructureCommands();
    const ObjectHandle first[] = {kept.created};
    REQUIRE(commands.DestroyObjects(scene.Header(), first).IsSuccess());
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    REQUIRE(scene.History().Undo());
    REQUIRE(scene.IsAlive(kept.created));

    const ObjectHandle second[] = {other.created};
    REQUIRE(commands.DestroyObjects(scene.Header(), second).IsSuccess());
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(scene.IsAlive(kept.created));
    CHECK(!scene.IsAlive(other.created));
    CHECK(scene.ComponentCount(actor) == before + 1);

    // 회수가 돈 뒤에도 지운 쪽은 undo로 돌아온다.
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(kept.created) && scene.IsAlive(other.created));
    REQUIRE(scene.History().Redo());

    REQUIRE(scene.Reopen());
    CHECK(scene.ComponentCount(scene.expanded.Expanded()) == before + 1);
}

// 인스턴스 안의 컴포넌트끼리는 붙이고, Actor의 루트와 밖은 거부한다.
TEST(PlacedPrefabStructure_AttachesInsideOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle actor = scene.expanded.Expanded();
    const TypeId type = GeneratedType<SceneComponent>::Id();
    const ObjectHandle first = scene.Add(actor, type).created;
    const ObjectHandle second = scene.Add(actor, type).created;
    const ObjectHandle plain = scene.SpawnPlain();
    REQUIRE(!first.IsNull() && !second.IsNull() && !plain.IsNull());
    editor::WorldCommands& commands = scene.Levels().StructureCommands();
    REQUIRE(commands.Attach(scene.Header(), second, first).IsSuccess());
    CHECK(scene.ParentOf(second) == first);

    const ObjectHandle outside = scene.RootOf(plain);
    CHECK(commands.Attach(scene.Header(), second, outside).issue ==
          CommandIssue::PlacedPrefabAttachment);
    CHECK(commands.Attach(scene.Header(), outside, first).issue ==
          CommandIssue::PlacedPrefabAttachment);
    CHECK(commands.Attach(scene.Header(), scene.RootOf(actor), outside).issue ==
          CommandIssue::PlacedPrefabAttachment);
    CHECK(commands.Detach(scene.Header(), scene.RootOf(actor)).issue ==
          CommandIssue::PlacedPrefabAttachment);
    CHECK(scene.ParentOf(second) == first);
    REQUIRE(scene.History().Undo());
    CHECK(scene.ParentOf(second) != first);
}

// 루트가 없는 Actor에는 새 루트가 될 컴포넌트를 더하지 않는다. 다른 컴포넌트는 더한다.
TEST(PlacedPrefabStructure_RefusesNewRoot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle actor = scene.expanded.Expanded();
    REQUIRE(scene.GetWorld().With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetRootComponent({}); }));
    const usize before = scene.ComponentCount(actor);
    CHECK(scene.Add(actor, GeneratedType<SceneComponent>::Id()).issue ==
          CommandIssue::PlacedPrefabRoot);
    CHECK(scene.ComponentCount(actor) == before);
    CHECK(scene.Add(actor, GeneratedType<ReferenceProbeComponent>::Id()).IsSuccess());
}

// 이벤트 바인딩이 있는 컴포넌트는 저장하지 못하므로 복제하지 않는다.
TEST(PlacedPrefabStructure_DuplicatesWithoutEvents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.expanded.Expanded();
    const ObjectHandle component =
        scene.Add(actor, GeneratedType<PrefabEventComponent>::Id()).created;
    REQUIRE(!component.IsNull());
    const usize before = scene.ComponentCount(actor);
    const ObjectHandle sources[] = {component};
    Array<ObjectHandle> copies(env.allocator);
    REQUIRE(scene.Levels()
                .StructureCommands()
                .DuplicateComponents(scene.Header(), sources, false, copies)
                .IsSuccess());
    CHECK(scene.ComponentCount(actor) == before + 1);

    auto function =
        world.Objects().Types().FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    REQUIRE(function);
    const Guid id = function.Value().Schema().id;
    auto bound =
        world.With<PrefabEventComponent>(component, [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), component, id).IsOk();
        });
    REQUIRE(bound && bound.Value());
    auto refusal = CheckComponentDuplicate(world, component);
    CHECK(refusal && refusal.Value() == ComponentDuplicateRefusal::PrefabInstance);
}

// 폴더는 배치가 갖는다. 폴더를 지우면 펼치지 못한 배치도 남은 조상으로 옮긴다.
TEST(PlacedPrefabStructure_FolderBelongsToPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    editor::EditDocument& document = *scene.Levels().Document();
    const ActorFolderTarget target = scene.Folders();
    const ObjectHandle actors[] = {scene.expanded.Expanded()};
    Guid outer;
    Guid inner;
    REQUIRE(ActorFolders::Create(target, document.Revision(), Guid{}, {}, {}, outer).IsSuccess());
    REQUIRE(
        ActorFolders::Create(target, document.Revision(), outer, actors, {}, inner).IsSuccess());
    CHECK(scene.Folder() == inner);
    auto own = world.With<Actor>(actors[0], [](Actor& value) noexcept { return value.FolderId(); });
    CHECK(own && own.Value() == Guid{});
    REQUIRE(scene.History().Undo());
    CHECK(scene.Folder() == Guid{});
    REQUIRE(scene.History().Redo());

    PrefabLevelPlacements& placements = *world.GetSubsystem<PrefabSubsystem>()->Placements();
    PrefabPlacement broken(env.allocator);
    broken.instanceGuid = Guid{0x42524f4bull, 1};
    broken.folderId = inner;
    REQUIRE(broken.prefab.TryAssign(FixedId(UnknownAssetId), StringView()));
    REQUIRE(placements.KeepPlacement(scene.Level(), broken));

    const Guid doomed[] = {inner};
    REQUIRE(ActorFolders::Delete(target, document.Revision(), doomed).IsSuccess());
    Array<PlacedPrefab> listed(env.allocator);
    REQUIRE(editor::ListPlacedPrefabs(world, scene.Level(), listed));
    REQUIRE(listed.Size() == 2);
    CHECK(listed[0].folder == outer && listed[1].folder == outer);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Folder() == inner);
    REQUIRE(scene.History().Redo());

    REQUIRE(scene.Reopen());
    CHECK(scene.Folder() == outer);
}

// 이름을 바꿔도 override가 생기지 않고 저장에 남는다. 같은 이름은 기록하지 않는다.
TEST(PlacedPrefabStructure_LabelBelongsToPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const Guid key = scene.Key();
    CHECK(scene.Label().View().IsEmpty());
    for (uint32 round = 0; round < 2; ++round) {
        TransactionScope scope(scene.History(), "Rename");
        REQUIRE(SetPlacedPrefabLabelRecorded(scene.History(), world, key, "North gate"));
    }

    CHECK(scene.History().UndoCount() == 1);
    CHECK(scene.Label().View() == "North gate");
    REQUIRE(scene.History().Undo());
    CHECK(scene.Label().View().IsEmpty());
    REQUIRE(scene.History().Redo());
    {
        TransactionScope scope(scene.History(), "Wrong");
        CHECK(SetPlacedPrefabLabelRecorded(scene.History(), world, FixedId(UnknownAssetId).value,
                                           "None")
                  .Error() == ErrorCode::NotFound);
    }

    REQUIRE(scene.Reopen());
    CHECK(scene.Label().View() == "North gate");
    PrefabWorld& prefabs = *scene.GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
    const PrefabInstanceRecord* record =
        prefabs.FindInstance(prefabs.InstanceOf(scene.expanded.Expanded()));
    REQUIRE(record != nullptr);
    CHECK(record->overrides.values.IsEmpty());
}

// 편집을 거치지 않은 밖의 참조는 저장이 거부하고, 어느 객체의 것인지 알린다.
TEST(PlacedPrefabStructure_ReportsWhatBlocksSaving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StructureScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle plain = scene.SpawnPlain();
    const ObjectHandle probe =
        scene.Add(scene.expanded.Expanded(), GeneratedType<ReferenceProbeComponent>::Id()).created;
    REQUIRE(!plain.IsNull() && !probe.IsNull());
    REQUIRE(EditScene::Point(world, probe, plain));
    REQUIRE(!scene.expanded.SaveSettled());
    const Span<const PlacedPrefabIssue> issues = scene.Levels().PlacedPrefabIssues();
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].key == scene.Key() && issues[0].node == probe && issues[0].blocksSave);

    REQUIRE(EditScene::Point(world, probe, {}));
    REQUIRE(scene.expanded.SaveSettled());
    CHECK(scene.Levels().PlacedPrefabIssues().IsEmpty());
}

} // namespace placed_prefab_structure_tests_file

#endif
