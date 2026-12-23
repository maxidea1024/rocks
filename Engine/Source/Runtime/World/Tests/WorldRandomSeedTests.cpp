#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// World 난수 seed와 객체 stream seed 시험이다(SL 6.3절 — World::Seed·RandomSeedOf).
using namespace rocks;
namespace world_random_seed_tests_file {

namespace {

class SeedActor final : public Actor {
    ROCKS_NATIVE_TYPE(SeedActor, Actor, 0x5b1e07c93da84f26ull, 0x9ac4d2716ef0385bull)

public:
    using Actor::Actor;
};

class SeedComponent final : public Component {
    ROCKS_NATIVE_TYPE(SeedComponent, Component, 0xe23f8a5d10c7469bull, 0x7d06b9e4f1283ac5ull)

public:
    using Component::Component;
};

struct Fixture {
    explicit Fixture(Optional<uint64> seed) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<SeedActor>() &&
                     Register<SeedComponent>();
        WorldDesc desc;
        desc.name = "Seed";
        desc.context = {0x53454544ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.seed = seed;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            registered = registered && world->Initialize().IsOk();
        }
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            world.Reset();
        }

        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == 2) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    ObjectHandle Spawn(Guid entity = Guid{}) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        auto actor = world->SpawnActor<SeedActor>(params);
        return actor ? actor.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[2];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

constexpr Guid PlacedA{0x1111, 0x2222};
constexpr Guid PlacedB{0x1111, 0x2223};

} // namespace

// 같은 World seed와 같은 Spawn 순서면 두 World의 같은 객체가 같은 seed를 받고, 객체끼리는 다르다.
TEST(WorldRandomSeed_RepeatsWithTheSameWorldSeed) {
    Fixture first(uint64{7});
    Fixture second(uint64{7});
    REQUIRE(first.registered && second.registered);
    CHECK(first.world->Seed() == 7 && second.world->Seed() == 7);

    uint64 seeds[5] = {};
    Fixture* fixtures[2] = {&first, &second};
    for (uint32 round = 0; round < 2; ++round) {
        World& world = *fixtures[round]->world;
        const ObjectHandle placed = fixtures[round]->Spawn(PlacedA);
        const ObjectHandle one = fixtures[round]->Spawn();
        const ObjectHandle two = fixtures[round]->Spawn();
        REQUIRE(!placed.IsNull() && !one.IsNull() && !two.IsNull());
        auto component = world.AddComponent<SeedComponent>(one);
        REQUIRE(component);
        const uint64 now[5] = {world.RandomSeedOf(ObjectHandle{}), world.RandomSeedOf(placed),
                               world.RandomSeedOf(one), world.RandomSeedOf(two),
                               world.RandomSeedOf(component.Value())};
        for (uint32 at = 0; at < 5; ++at) {
            for (uint32 other = 0; other < at; ++other) {
                CHECK(now[at] != now[other]);
            }

            CHECK(round == 0 || now[at] == seeds[at]);
            seeds[at] = now[at];
        }

        // 물을 때마다 같은 값이다.
        CHECK(world.RandomSeedOf(one) == now[2]);
    }
}

// 놓인 Actor의 seed는 Entity ID만 따르고, 게임 중 Spawn 순번을 밀지 않는다(스트리밍 시점이 게임 중
// 만든 객체의 난수를 바꾸지 않는다).
TEST(WorldRandomSeed_PlacedActorsDoNotShiftSpawnedActors) {
    Fixture first(uint64{7});
    Fixture second(uint64{7});
    REQUIRE(first.registered && second.registered);
    const ObjectHandle placedFirst = first.Spawn(PlacedA);
    const ObjectHandle spawnedFirst = first.Spawn();

    const ObjectHandle spawnedSecond = second.Spawn();
    const ObjectHandle otherSecond = second.Spawn(PlacedB);
    const ObjectHandle placedSecond = second.Spawn(PlacedA);
    CHECK(first.world->RandomSeedOf(placedFirst) == second.world->RandomSeedOf(placedSecond));
    CHECK(first.world->RandomSeedOf(spawnedFirst) == second.world->RandomSeedOf(spawnedSecond));
    CHECK(second.world->RandomSeedOf(otherSecond) != second.world->RandomSeedOf(placedSecond));
}

// World seed가 다르면 객체 seed도 다르다. seed를 주지 않으면 World마다 OS 난수다.
TEST(WorldRandomSeed_FollowsWorldSeed) {
    Fixture first(uint64{7});
    Fixture second(uint64{8});
    REQUIRE(first.registered && second.registered);
    CHECK(first.world->RandomSeedOf(first.Spawn(PlacedA)) !=
          second.world->RandomSeedOf(second.Spawn(PlacedA)));

    Fixture third{Optional<uint64>()};
    Fixture fourth{Optional<uint64>()};
    REQUIRE(third.registered && fourth.registered);
    CHECK(third.world->Seed() != fourth.world->Seed());
}

} // namespace world_random_seed_tests_file
