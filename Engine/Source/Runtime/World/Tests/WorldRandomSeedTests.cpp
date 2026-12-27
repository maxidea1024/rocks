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

    // 저장에서 되살리는 Spawn이다(ID를 주지만 실행마다 다른 값이다).
    ObjectHandle Respawn(Guid entity) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        params.spawnedDuringPlay = true;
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
constexpr Guid OtherRunA{0x3333, 0x2222};
constexpr Guid OtherRunB{0x3333, 0x2223};

} // namespace

// 같은 World seed와 같은 Spawn 순서면 두 World의 같은 객체가 같은 seed를 받고, 객체끼리는 다르다.
TEST(WorldRandomSeed_RepeatsWithTheSameWorldSeed) {
    Fixture first(uint64{7});
    Fixture second(uint64{7});
    REQUIRE(first.registered && second.registered);
    CHECK(first.world->Seed() == 7 && second.world->Seed() == 7);

    uint64 seeds[6] = {};
    Fixture* fixtures[2] = {&first, &second};
    for (uint32 round = 0; round < 2; ++round) {
        World& world = *fixtures[round]->world;
        const ObjectHandle placed = fixtures[round]->Spawn(PlacedA);
        const ObjectHandle one = fixtures[round]->Spawn();
        const ObjectHandle two = fixtures[round]->Spawn();
        REQUIRE(!placed.IsNull() && !one.IsNull() && !two.IsNull());
        auto component = world.AddComponent<SeedComponent>(one);
        auto sibling = world.AddComponent<SeedComponent>(one);
        REQUIRE(component && sibling);
        const uint64 now[6] = {world.RandomSeedOf(ObjectHandle{}),
                               world.RandomSeedOf(placed),
                               world.RandomSeedOf(one),
                               world.RandomSeedOf(two),
                               world.RandomSeedOf(component.Value()),
                               world.RandomSeedOf(sibling.Value())};
        for (uint32 at = 0; at < 6; ++at) {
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

// 저장에서 되살린 Actor의 Entity ID는 실행마다 다르다. 되살린 순번을 따르고, 게임 중 Spawn 순번은
// 밀지 않는다.
TEST(WorldRandomSeed_RespawnedActorsFollowTheirOwnOrder) {
    Fixture first(uint64{7});
    Fixture second(uint64{7});
    REQUIRE(first.registered && second.registered);
    const ObjectHandle one = first.Respawn(PlacedA);
    const ObjectHandle two = first.Respawn(PlacedB);
    const ObjectHandle spawned = first.Spawn();
    const ObjectHandle otherSpawned = second.Spawn();
    const ObjectHandle otherOne = second.Respawn(OtherRunA);
    const ObjectHandle otherTwo = second.Respawn(OtherRunB);
    REQUIRE(!one.IsNull() && !two.IsNull() && !spawned.IsNull());
    REQUIRE(!otherOne.IsNull() && !otherTwo.IsNull() && !otherSpawned.IsNull());
    CHECK(first.world->RandomSeedOf(one) == second.world->RandomSeedOf(otherOne));
    CHECK(first.world->RandomSeedOf(two) == second.world->RandomSeedOf(otherTwo));
    CHECK(first.world->RandomSeedOf(spawned) == second.world->RandomSeedOf(otherSpawned));
    CHECK(first.world->RandomSeedOf(one) != first.world->RandomSeedOf(two));
    CHECK(first.world->RandomSeedOf(one) != first.world->RandomSeedOf(spawned));
}

// 저장하지 않는 Actor(SpawnParams::transient)는 만드는 때가 카메라와 화면에 달려 있다. 게임 중
// Spawn 순번을 밀지 않아야 다른 Actor의 난수가 실행마다 같다.
TEST(WorldRandomSeed_TransientActorsDoNotShiftSpawnedActors) {
    Fixture first(uint64{7});
    Fixture second(uint64{7});
    REQUIRE(first.registered && second.registered);
    SpawnParams transient;
    transient.transient = true;
    REQUIRE(first.world->SpawnActor<SeedActor>(transient));
    const ObjectHandle spawned = first.Spawn();
    REQUIRE(first.world->SpawnActor<SeedActor>(transient));
    const ObjectHandle next = first.Spawn();
    const ObjectHandle otherSpawned = second.Spawn();
    const ObjectHandle otherNext = second.Spawn();
    REQUIRE(!spawned.IsNull() && !next.IsNull() && !otherSpawned.IsNull() && !otherNext.IsNull());
    CHECK(first.world->RandomSeedOf(spawned) == second.world->RandomSeedOf(otherSpawned));
    CHECK(first.world->RandomSeedOf(next) == second.world->RandomSeedOf(otherNext));

    // 이어받을 영속 ID가 없다.
    transient.entityGuid = PlacedA;
    auto named = first.world->SpawnActor<SeedActor>(transient);
    REQUIRE(!named);
    CHECK(named.Error() == ErrorCode::InvalidArgument);
}

// seed 값 자체를 고정한다. 해시나 섞는 순서가 바뀌면 남겨 둔 World seed로 같은 실행을 되풀이하지
// 못하므로, 이 값이 달라지는 변경은 의도한 것이어야 한다.
TEST(WorldRandomSeed_ValuesStayTheSame) {
    Fixture fixture(uint64{7});
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    const ObjectHandle placed = fixture.Spawn(PlacedA);
    const ObjectHandle spawned = fixture.Spawn();
    const ObjectHandle respawned = fixture.Respawn(PlacedB);
    REQUIRE(!placed.IsNull() && !spawned.IsNull() && !respawned.IsNull());
    auto component = world.AddComponent<SeedComponent>(placed);
    REQUIRE(component);
    CHECK(world.RandomSeedOf(ObjectHandle{}) == 0xda69973d2e09bc2cull);
    CHECK(world.RandomSeedOf(placed) == 0x3d8460ac346630afull);
    // 순번 1은 World가 시작할 때 만든 persistent Level의 WorldSettings다.
    CHECK(world.RandomSeedOf(world.LevelWorldSettings(world.PersistentLevel())) ==
          0x6695f9e94d9b5ab3ull);
    CHECK(world.RandomSeedOf(spawned) == 0xced8941864185340ull);
    CHECK(world.RandomSeedOf(respawned) == 0xbc9ad35069119744ull);
    // 이름은 "SeedComponent_0"이다.
    CHECK(world.RandomSeedOf(component.Value()) == 0x46d0dce4315efc81ull);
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
