// 막힌 자리에 만드는 prefab의 시험이다(Docs/Design/PhysicsModule 5.7절): 값마다의 결과, 추적
// 인스턴스, 레벨의 배치, 부모에 붙는 것과 루트가 여럿인 것, 묶음 spawn.
#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>

using namespace rocks;
using world_fixture::SpawnCollisionCrate;
namespace prefab_spawn_collision_tests_file {

using namespace prefab_expand_test_support;

namespace {

constexpr uint64 SceneContext = 0x5350434f;
constexpr double SpotTolerance = 0.5; // cm
// 상자 하나가 막고 있는 자리와 그 상자에서 5 cm 겹친 자리다.
constexpr Vec3d Taken(1000.0, 0.0, 0.0);
constexpr Vec3d Beside(Taken.x - 2.0 * SpawnCollisionCrate::HalfSize + 5.0, 0.0, 0.0);
constexpr Vec3d BesideExit(Taken.x - 2.0 * SpawnCollisionCrate::HalfSize, 0.0, 0.0);

struct CollisionScene {
    explicit CollisionScene(uint64 context) noexcept : scene(SceneContext + context) {
        const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "PrefabSpawnCollision";
        desc.context = {SceneContext, context};
        desc.objects.names = &scene.names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = subsystems;
        auto made = UniquePtr<World>::TryMake(scene.allocator, scene.allocator, scene.types, desc);
        if (!made) {
            return;
        }

        scene.target = Move(made.Value());
        ready = scene.Ready() && !Block().IsNull();
    }

    ObjectHandle Block() noexcept {
        SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), Taken, Vec3d::One()));
        params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
        auto block = scene.target->SpawnActor<SpawnCollisionCrate>(params);
        return block ? block.Value() : ObjectHandle{};
    }

    // 상자 count개의 원형이다.
    SharedPtr<const PrefabArchetype> Crates(usize count) noexcept {
        ObjectHandle roots[2];
        for (usize index = 0; index < count; ++index) {
            roots[index] = scene.Author<SpawnCollisionCrate>();
        }

        auto input = scene.PlainInput(Span<const ObjectHandle>(roots, count), AssetA);
        if (input.Get() == nullptr) {
            return {};
        }

        auto made =
            ResolvePrefabArchetype(scene.allocator, scene.types, scene.configuration, Move(*input));
        CHECK(made);
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& prefab,
                                    const SpawnPrefabParams& params) noexcept {
        return SpawnPrefabArchetype(*scene.prefabs, prefab, params);
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        const auto root = scene.target->With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool IsAt(ObjectHandle actor, const Vec3d& expected) noexcept {
        const auto location = scene.target->With<SceneComponent>(
            RootOf(actor),
            [](const SceneComponent& root) noexcept { return root.WorldLocation(); });
        return location && (location.Value() - expected).Length() < SpotTolerance;
    }

    void Remove(const PrefabSpawnResult& spawned) noexcept {
        for (const ObjectHandle actor : spawned.actors) {
            CHECK(scene.target->DestroyActor(actor));
        }

        CHECK(scene.target->Tick(1.0 / 60.0));
    }

    ExpandScene scene;
    bool ready = false;
};

SpawnPrefabParams At(const Vec3d& place,
                     SpawnCollisionMethod method = SpawnCollisionMethod::Default) noexcept {
    SpawnPrefabParams params;
    params.transform.translation = place;
    params.spawnCollision = method;
    return params;
}

} // namespace

// Default는 루트 Actor의 값(AdjustOrFail)이다. 추적하는 인스턴스도 같다. 만들지 않으면 아무것도
// 남지 않는다.
TEST(PrefabSpawnCollision_FollowsTheMethod) {
    CollisionScene test(1);
    REQUIRE(test.ready);
    const auto prefab = test.Crates(1);
    REQUIRE(prefab.Get() != nullptr);
    const usize before = test.scene.SpawnedCount();
    for (const bool tracked : {false, true}) {
        struct Row {
            SpawnCollisionMethod method;
            Vec3d expected;
        };
        const Row rows[] = {{SpawnCollisionMethod::Default, BesideExit},
                            {SpawnCollisionMethod::AdjustOrSpawn, BesideExit},
                            {SpawnCollisionMethod::AlwaysSpawn, Beside}};
        for (const Row& row : rows) {
            SpawnPrefabParams params = At(Beside, row.method);
            params.tracked = tracked;
            const auto spawned = test.Spawn(prefab, params);
            REQUIRE(spawned);
            REQUIRE(spawned.Value().actors.Size() == 1);
            CHECK(test.IsAt(spawned.Value().actors[0], row.expected));
            test.Remove(spawned.Value());
        }

        SpawnPrefabParams refused = At(Beside, SpawnCollisionMethod::FailIfBlocked);
        refused.tracked = tracked;
        refused.instanceGuid = Guid{0x5350434f, 7};
        const auto failed = test.Spawn(prefab, refused);
        CHECK(!failed && failed.Error() == ErrorCode::NotFound);
        CHECK(test.scene.target->Tick(1.0 / 60.0));
        CHECK(test.scene.SpawnedCount() == before);

        // 같은 인스턴스를 빈자리에 다시 만들 수 있다.
        refused.transform.translation = Vec3d();
        const auto again = test.Spawn(prefab, refused);
        REQUIRE(again);
        CHECK(test.IsAt(again.Value().actors[0], Vec3d()));
        test.Remove(again.Value());
    }
}

// 자리가 정해진 것은 그 자리에 만든다. 그런 것에 다른 값을 직접 주면 받지 않는다.
TEST(PrefabSpawnCollision_KeepsFixedPlaces) {
    CollisionScene test(2);
    REQUIRE(test.ready);
    const auto one = test.Crates(1);
    const auto two = test.Crates(2);
    REQUIRE((one.Get() != nullptr && two.Get() != nullptr));
    const auto holder = test.scene.target->SpawnActor<SpawnCollisionCrate>();
    REQUIRE(holder);
    enum class Place : uint8 {
        Level,
        Parent,
        Shared
    };
    for (const Place place : {Place::Level, Place::Parent, Place::Shared}) {
        const auto& prefab = place == Place::Shared ? two : one;
        SpawnPrefabParams params = At(Beside);
        params.fromLevel = place == Place::Level;
        params.attachParent = place == Place::Parent ? test.RootOf(holder.Value()) : ObjectHandle{};
        for (const SpawnCollisionMethod method :
             {SpawnCollisionMethod::Default, SpawnCollisionMethod::AlwaysSpawn}) {
            params.spawnCollision = method;
            const auto spawned = test.Spawn(prefab, params);
            REQUIRE(spawned);
            for (const ObjectHandle actor : spawned.Value().actors) {
                CHECK(test.IsAt(actor, Beside));
            }

            test.Remove(spawned.Value());
        }

        params.spawnCollision = SpawnCollisionMethod::AdjustOrSpawn;
        const auto refused = test.Spawn(prefab, params);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace prefab_spawn_collision_tests_file
