#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/SimulationChanges.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 도는 게임에서 움직이거나 바뀐 prefab 인스턴스를 편집 World에 남기는 시험이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "옮기기(E4)"). 같은 레벨을 연 두 세션의 하나를 게임으로 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_simulation_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::FindPlacedPrefab;
using editor::HasSimulationChanges;
using editor::KeepSimulationChanges;
using editor::PlacePrefabsRecorded;
using editor::SimulationChanges;
using editor::TransactionScope;
using world_fixture::SubobjectSceneComponent;

namespace {

PrefabWorld& PrefabsOf(EditScene& scene) noexcept {
    return *scene.GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
}

ObjectHandle PartOf(EditScene& scene) noexcept {
    auto part = scene.GetWorld().With<SubobjectActor>(
        scene.expanded.Expanded(), [](SubobjectActor& actor) noexcept { return actor.Part(); });
    return part ? part.Value() : ObjectHandle{};
}

Result<SimulationChanges> KeepAll(EditScene& edit, EditScene& game,
                                  Span<const ObjectHandle> actors) noexcept {
    return KeepSimulationChanges(edit.env.allocator, *edit.expanded.levels->Document(),
                                 game.GetWorld(), actors);
}

bool HasAny(EditScene& edit, EditScene& game, Span<const ObjectHandle> actors) noexcept {
    return HasSimulationChanges(edit.env.allocator, *edit.expanded.levels->Document(),
                                game.GetWorld(), actors);
}

// actor의 루트를 월드에서 delta만큼 움직인다.
bool Push(EditScene& scene, ObjectHandle actor, const Vec3d& delta) noexcept {
    World& world = scene.GetWorld();
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return false;
    }

    auto moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& component) noexcept {
        const Transform at = component.WorldTransformOrComponents();
        return component.SetWorldLocationAndRotation(at.translation + delta, at.rotation);
    });
    world.FlushDeferredEditEffects();
    return moved.IsOk();
}

} // namespace

// 움직인 인스턴스는 배치의 자리가 바뀌고 루트의 값은 그대로다. 안의 값은 override로 남는다.
TEST(PlacedPrefabSimulation_KeepsPlaceAndValues) {
    AssetEnv editEnv;
    AssetEnv gameEnv;
    REQUIRE(editEnv.Ready() && gameEnv.Ready());
    EditScene edit(editEnv);
    EditScene game(gameEnv);
    REQUIRE(edit.Start() && game.Start());
    const ObjectHandle gameActors[] = {game.expanded.Expanded()};
    CHECK(!HasAny(edit, game, gameActors));

    const Transform before = FindPlacedPrefab(edit.GetWorld(), edit.expanded.Expanded()).transform;
    const Vec3d delta(30.0, -20.0, 5.0);
    REQUIRE(Push(game, gameActors[0], delta));
    // setting은 Inspector에서 고칠 수 없는 필드라 옮기지 않는다.
    REQUIRE(game.GetWorld().With<SubobjectSceneComponent>(
        PartOf(game), [](SubobjectSceneComponent& part) noexcept {
            part.setting = 33;
            part.SetShouldUpdatePhysicsVolume(!part.ShouldUpdatePhysicsVolume());
        }));
    CHECK(HasAny(edit, game, gameActors));

    const usize recorded = edit.History().UndoCount();
    auto kept = KeepAll(edit, game, gameActors);
    REQUIRE(kept);
    CHECK(kept.Value().placedPrefabs == 0 && kept.Value().unevenPrefabs == 0);
    CHECK(kept.Value().actors == 1 && kept.Value().properties == 2);
    CHECK(edit.History().UndoCount() == recorded + 1);
    const auto placeNow = [&]() noexcept {
        return FindPlacedPrefab(edit.GetWorld(), edit.expanded.Expanded()).transform.translation;
    };
    const auto valueOf = [](EditScene& scene) noexcept {
        auto read = scene.GetWorld().With<SubobjectSceneComponent>(
            PartOf(scene), [](SubobjectSceneComponent& part) noexcept {
                return part.ShouldUpdatePhysicsVolume() ? 1 : 0;
            });
        return read ? read.Value() : -1;
    };
    CHECK(placeNow().Equals(before.translation + delta, 1.0e-6));
    CHECK(valueOf(edit) == valueOf(game) && valueOf(edit) != -1);
    CHECK(!HasAny(edit, game, gameActors));

    REQUIRE(edit.History().Undo());
    CHECK(placeNow() == before.translation);
    CHECK(valueOf(edit) != valueOf(game) && valueOf(edit) != -1);
}

// 루트 둘이 따로 움직이면 자리를 두고 수를 알린다. 함께 움직이면 통째로 옮긴다.
TEST(PlacedPrefabSimulation_RefusesUnevenRoots) {
    AssetEnv editEnv;
    AssetEnv gameEnv;
    REQUIRE(editEnv.Ready() && gameEnv.Ready());
    EditScene edit(editEnv);
    EditScene game(gameEnv);
    REQUIRE(edit.Start() && game.Start() && edit.AuthorPair() && game.AuthorPair());
    Guid key;
    {
        TransactionScope scope(edit.History(), "Place");
        const PrefabPlace place[] = {PlaceAt(PairPrefabId, 100.0)};
        REQUIRE(PlacePrefabsRecorded(edit.History(), edit.GetWorld(), edit.Level(), place,
                                     Span<Guid>(&key, 1)));
    }

    // 게임에도 같은 배치를 펼친다.
    PrefabWorld& prefabs = PrefabsOf(edit);
    const PrefabInstanceRecord* record = prefabs.FindInstance(prefabs.FindInstanceByGuid(key));
    REQUIRE(record != nullptr);
    PrefabPlacement placement(gameEnv.allocator);
    placement.instanceGuid = record->instanceGuid;
    placement.transform = record->transform;
    REQUIRE(placement.prefab.TryAssign(FixedId(PairPrefabId), StringView()));
    REQUIRE(SpawnPrefabPlacement(*game.GetWorld().GetSubsystem<PrefabSubsystem>()->Placements(),
                                 game.Level(), placement));
    const Array<ObjectHandle> roots = game.ActorsOf(key);
    REQUIRE(roots.Size() == 2);

    REQUIRE(Push(game, roots[0], Vec3d(10.0, 0.0, 0.0)));
    CHECK(HasAny(edit, game, roots.View()));
    auto uneven = KeepAll(edit, game, roots.View());
    REQUIRE(uneven);
    CHECK(uneven.Value().unevenPrefabs == 1 && uneven.Value().properties == 0);
    const Array<ObjectHandle> placed = edit.ActorsOf(key);
    REQUIRE(placed.Size() == 2);
    CHECK(FindPlacedPrefab(edit.GetWorld(), placed[0]).transform.translation ==
          Vec3d(100.0, 0.0, 0.0));

    // Actor 하나만 골라도 인스턴스 전체다.
    REQUIRE(Push(game, roots[1], Vec3d(10.0, 0.0, 0.0)));
    auto kept = KeepAll(edit, game, Span<const ObjectHandle>(roots.Data(), 1));
    REQUIRE(kept);
    CHECK(kept.Value().unevenPrefabs == 0 && kept.Value().properties == 1);
    CHECK(FindPlacedPrefab(edit.GetWorld(), placed[0])
              .transform.translation.Equals(Vec3d(110.0, 0.0, 0.0), 1.0e-6));
}

} // namespace placed_prefab_simulation_tests_file

#endif
