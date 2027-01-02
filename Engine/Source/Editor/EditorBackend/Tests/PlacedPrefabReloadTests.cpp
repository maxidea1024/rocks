#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 놓은 prefab 인스턴스를 지운 사이에 클래스를 다시 올리고 undo하는 시험이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절). 런타임의 되살리기는 PrefabVanishedLiveTests.cpp가 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_reload_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::DestroyActorsRecorded;
using editor::ObjectRemapInput;
using editor::ObjectReplaceScope;
using editor::PlacePrefabsRecorded;
using editor::TransactionScope;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;

namespace {

constexpr uint64 ReloadPrefabId = 5893;
constexpr StringView ReloadPrefabPath = "/Game/Props/Reloaded";
constexpr uint64 ReloadSalt = 12;
constexpr Guid ReloadRootNode{0x524c4f41ull, 1};

// PlacedActor를 직접 등록해 token을 쥔다. 장면의 모듈 등록은 이미 있는 타입을 건너뛰므로 장면보다
// 먼저 부르고, 장면이 없어진 뒤에 지운다.
struct ReloadedClass {
    explicit ReloadedClass(AssetEnv& owner) noexcept : env(owner) {
    }

    ~ReloadedClass() {
        if (registered) {
            CHECK(env.types.Unregister(token));
        }
    }

    ReloadedClass(const ReloadedClass&) = delete;
    ReloadedClass& operator=(const ReloadedClass&) = delete;

    template <class T>
    bool Add() noexcept {
        return env.modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops())
            .IsOk();
    }

    bool Register() noexcept {
        if (!RegisterWorldTypes(env.modules) || !Add<PlacedRoot>() || !Add<PlacedArm>() ||
            !Add<PlacedMount>()) {
            return false;
        }

        auto made = env.types.Register(GeneratedType<PlacedActor>::Schema(),
                                       GeneratedType<PlacedActor>::Ops());
        registered = made.IsOk();
        if (registered) {
            token = made.Value();
        }

        return registered;
    }

    // arm 선언을 뺀 클래스를 새 revision으로 올린다.
    bool DropArm() noexcept {
        ClassWithoutSubobject next(env.allocator);
        if (!next.Begin<PlacedActor>() || !next.Remove("arm")) {
            return false;
        }

        next.DropDefaultsHook();
        auto revised = env.types.RegisterRevision(token, next.Schema(), next.Ops());
        if (revised) {
            token = revised.Value();
        }

        return revised.IsOk();
    }

    AssetEnv& env;
    TypeRegistrationToken token{};
    bool registered = false;
};

struct ReloadScene : EditScene {
    using EditScene::EditScene;

    bool AuthorPlaced() noexcept {
        UniquePtr<World> author = MakeGroupWorld(env, "ReloadAuthor", ReloadSalt);
        if (author.Get() == nullptr) {
            return false;
        }

        SessionScene& base = expanded.group.base;
        bool saved = false;
        auto level = author->CreateLevel("Author");
        auto path = ParseLogicalPath(env.allocator, ReloadPrefabPath);
        if (level && path) {
            SpawnParams params;
            params.level = level.Value();
            params.entityGuid = ReloadRootNode;
            auto actor = author->SpawnActor<PlacedActor>(params);
            auto scope = base.session.BeginWrite();
            if (actor && scope &&
                base.session.Packages().Create(path.Value(), GeneratedType<PrefabAsset>::Id(),
                                               FixedId(ReloadPrefabId))) {
                const ObjectHandle roots[] = {actor.Value()};
                saved = SavePrefab(env.allocator, base.session.Packages(), scope.Value().Lock(),
                                   *author, MakePrefabBodySaveInput(roots), FixedId(ReloadPrefabId))
                            .IsOk();
            }
        }

        return author->Shutdown().IsOk() && saved &&
               base.session.Packages().Close(FixedId(ReloadPrefabId)).IsOk();
    }

    const PrefabInstanceRecord* RecordOf(ObjectHandle actor) noexcept {
        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        return prefabs.FindInstance(prefabs.InstanceOf(actor));
    }

    usize ComponentCount(ObjectHandle actor) noexcept {
        auto count = GetWorld().With<Actor>(
            actor, [](Actor& value) noexcept { return value.Components().Size(); });
        return count ? count.Value() : 0;
    }

    // 사라진 선언은 지움 override가 아니라 원형에서 빠진 노드다.
    void CheckWithoutArm(ObjectHandle actor) noexcept {
        const PrefabInstanceRecord* record = RecordOf(actor);
        REQUIRE(record != nullptr);
        CHECK(record->archetype->NodeCount() == 3);
        CHECK(record->lostNodes.IsEmpty());
        CHECK(record->overrides.removed.IsEmpty());
        CHECK(ComponentCount(actor) == 2);
    }
};

} // namespace

TEST(PlacedPrefabReload_UndoAfterDeclarationVanished) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReloadedClass reloaded(env);
    REQUIRE(reloaded.Register());
    ReloadScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPlaced());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid key;
    const PrefabPlace place[] = {PlaceAt(ReloadPrefabId, 50.0)};
    {
        TransactionScope scope(history, "Place");
        REQUIRE(PlacePrefabsRecorded(history, world, scene.Level(), place, Span<Guid>(&key, 1)));
    }

    Array<ObjectHandle> actors = scene.ActorsOf(key);
    REQUIRE(actors.Size() == 1);
    const ObjectHandle actor = actors[0];
    REQUIRE(scene.ComponentCount(actor) == 3);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {actor};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    REQUIRE(!scene.IsAlive(actor));

    // 셸이 저장 compile 뒤에 하는 차례다: 새 revision을 올리고 기록부에 알린다.
    REQUIRE(reloaded.DropArm());
    {
        ObjectReplaceScope scope(history);
        REQUIRE(scope.IsOpen());
        const TypeId revised[] = {TypeIdOf<PlacedActor>()};
        ObjectRemapInput input;
        input.revisedTypes = revised;
        auto remapped = history.RemapObjects(input);
        REQUIRE(remapped);
        CHECK(!remapped.Value().reset);
    }

    REQUIRE(history.Undo());
    REQUIRE(scene.IsAlive(actor));
    scene.CheckWithoutArm(actor);
    REQUIRE(history.Redo());
    CHECK(!scene.IsAlive(actor));
    REQUIRE(history.Undo());
    REQUIRE(scene.IsAlive(actor));
    scene.CheckWithoutArm(actor);

    // 저장이 되고, 다시 열어도 지움 override가 생기지 않는다.
    REQUIRE(scene.expanded.SaveSettled());
    REQUIRE(scene.expanded.levels->Close(true));
    REQUIRE(scene.expanded.levels->Open(FixedId(GroupLevelId)));
    actors = scene.ActorsOf(key);
    REQUIRE(actors.Size() == 1);
    scene.CheckWithoutArm(actors[0]);
}

} // namespace placed_prefab_reload_tests_file

#endif
