#include "PrefabStreamingGameTestScene.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <math.h>
#include <stdio.h>

// 바깥 스트리밍 레벨에 구운 안쪽 레벨이 별도 Level로 읽은 것과 같은 World를 만드는
// 시험이다(Docs/Design/WorldStreaming 3.8절 3·8·9, 5.5절 WS7): 같은 저장본을 Standalone과
// Embedded로 차례로 쿠킹해 실행하고, 안쪽 Actor와 안쪽 prefab 배치가 펼친 Actor의 Entity ID·자리와
// 배치를 가리키는 약한 참조가 같은지 본다.
namespace rocks::prefab_level_embed_runtime_tests_file {

using namespace prefab_streaming_game_test;

namespace {

constexpr uint64 InnerLevelId = 5731;
constexpr const char* InnerLevelPath = "/Game/Maps/EmbedRuntimeInner";
constexpr double InnerActorX = 10.0;
constexpr double FirstInstanceY = 500.0;
constexpr double SecondInstanceY = -700.0;
constexpr double PlaceTolerance = 1.0e-6;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;
constexpr usize InstanceCount = 2;
// 아무도 가리키지 않아 공간 셀로 가는 배치다. FirstInstance는 자리 없는 keeper와 묶여 주 본문에
// 든다.
constexpr Guid FreeInstance{0x50464652ull, 0x7ull};
constexpr double FreeX = 200.0;
// 안쪽 레벨 하나가 World에 두는 Actor 수다(SubobjectActor·keeper·펼친 prefab Actor 둘).
constexpr usize ActorsPerInstance = 4;

// 안쪽 레벨을 저장한다: SubobjectActor 하나, prefab 배치 둘, 첫 배치의 part를 약하게 가리키는
// keeper 하나다. 레벨 지역 keeper Entity ID를 준다.
bool SaveInnerLevel(PlacementScene& scene, Guid& keeperEntity) noexcept {
    auto logical = ParseLogicalPath(scene.env.allocator, InnerLevelPath);
    if (!logical || !NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                   logical.Value(), FixedId(InnerLevelId))) {
        return false;
    }

    EditorSide side(scene);
    if (!side.Start(2)) {
        return false;
    }

    World& world = *side.world;
    auto opened = OpenLevel(scene.env.allocator, *scene.set, world, FixedId(InnerLevelId));
    if (!opened) {
        return false;
    }

    side.level = opened.Value().level;
    auto plain =
        world.SpawnActor<SubobjectActor>(SpawnParams::At(At(InnerActorX, 0.0, 0.0), side.level));
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto free = side.Place(FreeInstance, At(FreeX, 0.0, 0.0));
    if (!plain || !placed || !free) {
        return false;
    }

    const ObjectHandle probe = SpawnProbe<SaveActor>(world, side.level);
    const ObjectHandle part = PartOf(world, side.ActorOf(placed.Value()));
    if (probe.IsNull() || part.IsNull()) {
        return false;
    }

    auto linked =
        world.With<ExpandedReferenceProbe>(probe, [&](ExpandedReferenceProbe& value) noexcept {
            value.single = WeakObjectRef<Object>(part);
            return value.GetOwner();
        });
    if (!linked) {
        return false;
    }

    keeperEntity = EntityOf(world, linked.Value());
    return world.Settle().IsOk() && SaveLevel(scene.env.allocator, *scene.set, scene.lock, world,
                                              side.level, FixedId(InnerLevelId))
                                        .IsOk();
}

// 안쪽 레벨을 가리키는 인스턴스 둘이 있는 스트리밍 레벨을 저장한다.
bool SaveOuterLevel(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(3) || !side.Open()) {
        return false;
    }

    World& world = *side.world;
    Transform turned = At(0.0, SecondInstanceY, 0.0);
    turned.rotation = Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
    const Transform places[InstanceCount] = {At(0.0, FirstInstanceY, 0.0), turned};
    for (const Transform& place : places) {
        auto actor = world.SpawnActor<LevelInstanceActor>(SpawnParams::At(place, side.level));
        if (!actor ||
            !world.With<LevelInstanceActor>(actor.Value(), [](LevelInstanceActor& value) noexcept {
                return value.level.TryAssign(FixedId(InnerLevelId), "");
            })) {
            return false;
        }
    }

    auto enabled = world.With<WorldSettings>(
        world.LevelWorldSettings(side.level),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; });
    return enabled && side.Save().IsOk();
}

// 바깥 레벨의 인스턴스 모두의 실행 방식을 바꿔 다시 저장한다. entities는 인스턴스 Actor의 World 안
// Entity ID다(Entity 순이 아니다).
bool SetBehavior(PlacementScene& scene, uint64 salt, LevelInstanceRuntimeBehavior behavior,
                 Guid (&entities)[InstanceCount]) noexcept {
    EditorSide side(scene);
    if (!side.Start(salt) || !side.Open()) {
        return false;
    }

    World& world = *side.world;
    Array<ObjectHandle> actors(scene.env.allocator);
    auto listed = world.With<Level>(
        side.level, [&](Level& value) noexcept { return actors.TryAppend(value.Actors()).IsOk(); });
    if (!listed || !listed.Value()) {
        return false;
    }

    usize count = 0;
    for (const ObjectHandle actor : actors) {
        if (!world.With<LevelInstanceActor>(actor, [&](LevelInstanceActor& value) noexcept {
                value.runtimeBehavior = behavior;
            })) {
            continue;
        }

        if (count == InstanceCount) {
            return false;
        }

        entities[count] = world.GetEntityId(actor);
        ++count;
    }

    return count == InstanceCount && side.Save().IsOk();
}

// World 안 Actor 하나의 비교 값이다.
struct WorldActorRow {
    Guid entity;
    Vec3d location;
};

struct WorldRows {
    WorldActorRow rows[InstanceCount * ActorsPerInstance];
    usize count = 0;
};

Vec3d LocationOf(World& world, ObjectHandle actor) noexcept {
    auto location = world.With<SceneComponent>(
        RootOf(world, actor), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
    return location ? location.Value() : Vec3d();
}

bool AddRow(World& world, ObjectHandle actor, WorldRows& out) noexcept {
    if (actor.IsNull() || out.count == InstanceCount * ActorsPerInstance) {
        return false;
    }

    out.rows[out.count] = WorldActorRow{world.GetEntityId(actor), LocationOf(world, actor)};
    ++out.count;
    return true;
}

// keeper의 약한 참조가 같은 레벨 인스턴스의 펼친 part를 가리키는지다.
bool KeeperSeesItsPart(World& world, ObjectHandle keeper, ObjectHandle expanded) noexcept {
    ObjectHandle probe{};
    Array<ObjectHandle> components(world.Objects().ObjectAllocator());
    (void)world.With<Actor>(
        keeper, [&](Actor& value) noexcept { (void)components.TryAppend(value.Components()); });
    for (const ObjectHandle component : components) {
        if (world.With<ExpandedReferenceProbe>(component,
                                               [](ExpandedReferenceProbe&) noexcept {})) {
            probe = component;
        }
    }

    const ObjectHandle part = PartOf(world, expanded);
    return !probe.IsNull() && !part.IsNull() && ReadProbe(world, probe).single == part;
}

// 인스턴스 Actor entity가 별도 Level로 읽은 안쪽 레벨의 Actor를 out에 더한다.
bool AddStandalone(StreamedPrefabGame& game, const Guid& entity, const Guid& keeperEntity,
                   WorldRows& out) noexcept {
    World& world = *game.world;
    const ObjectHandle level = game.instances->GetLoadedLevel(world.FindActorByEntityId(entity));
    const Guid instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(entity);
    auto loaded = world.GetLevelInstanceGuid(level);
    if (!loaded || loaded.Value() != instance) {
        return false;
    }

    Array<ObjectHandle> actors(world.Objects().ObjectAllocator());
    (void)world.With<Level>(level,
                            [&](Level& value) noexcept { (void)actors.TryAppend(value.Actors()); });
    const ObjectHandle expanded = game.ExpandedOf(FirstInstance, instance);
    const ObjectHandle free = game.ExpandedOf(FreeInstance, instance);
    ObjectHandle keeper{};
    for (const ObjectHandle actor : actors) {
        if (EntityOf(world, actor) == keeperEntity) {
            keeper = actor;
        }

        const bool plain = actor != expanded && actor != free &&
                           world.With<SubobjectActor>(actor, [](SubobjectActor&) noexcept {});
        if ((plain || actor == keeper) && !AddRow(world, actor, out)) {
            return false;
        }
    }

    return AddRow(world, expanded, out) && AddRow(world, free, out) &&
           KeeperSeesItsPart(world, keeper, expanded);
}

bool HasInstances(StreamedPrefabGame& game, const Guid (&entities)[InstanceCount]) noexcept {
    for (const Guid& entity : entities) {
        const Guid instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(entity);
        if (game.ExpandedOf(FirstInstance, instance).IsNull() ||
            game.ExpandedOf(FreeInstance, instance).IsNull()) {
            return false;
        }
    }

    return true;
}

bool SamePlace(const Vec3d& left, const Vec3d& right) noexcept {
    const bool same = fabs(left.x - right.x) <= PlaceTolerance &&
                      fabs(left.y - right.y) <= PlaceTolerance &&
                      fabs(left.z - right.z) <= PlaceTolerance;
    if (!same) {
        printf("  embedded (%.12g, %.12g, %.12g), standalone (%.12g, %.12g, %.12g)\n", left.x,
               left.y, left.z, right.x, right.y, right.z);
    }

    return same;
}

} // namespace

TEST(PrefabLevelEmbed_MatchesStandaloneWorld) {
    PlacementScene scene("prefab-level-embed-runtime");
    REQUIRE(scene.ready);
    Guid keeper;
    REQUIRE(SaveInnerLevel(scene, keeper));
    REQUIRE(SaveOuterLevel(scene));

    // 별도 Level로 읽은 World다.
    Guid entities[InstanceCount];
    REQUIRE(SetBehavior(scene, 4, LevelInstanceRuntimeBehavior::Standalone, entities));
    WorldRows expected;
    {
        const uint64 inner[] = {InnerLevelId};
        StreamedPrefabGame game(scene, inner);
        REQUIRE(game.ready);
        REQUIRE(game.RunUntil([&]() noexcept { return HasInstances(game, entities); }));
        for (const Guid& entity : entities) {
            CHECK(!game.world->FindActorByEntityId(entity).IsNull());
            REQUIRE(AddStandalone(game, entity, keeper, expected));
        }

        CHECK(game.streaming->Stats().failedCells == 0);
    }

    REQUIRE(expected.count == InstanceCount * ActorsPerInstance);
    for (usize index = 0; index < expected.count; ++index) {
        CHECK(expected.rows[index].entity != Guid{});
        for (usize other = index + 1; other < expected.count; ++other) {
            CHECK(expected.rows[index].entity != expected.rows[other].entity);
        }
    }

    // 바깥 레벨에 구운 World다. 안쪽 레벨은 쿠킹하지도 배포하지도 않는다.
    Guid embeddedEntities[InstanceCount];
    REQUIRE(SetBehavior(scene, 5, LevelInstanceRuntimeBehavior::Embedded, embeddedEntities));
    StreamedPrefabGame game(scene, {});
    REQUIRE(game.ready);
    REQUIRE(game.RunUntil([&]() noexcept { return HasInstances(game, entities); }));
    World& world = *game.world;
    for (usize index = 0; index < InstanceCount; ++index) {
        // 인스턴스 Actor는 남지 않는다.
        CHECK(embeddedEntities[index] == entities[index]);
        CHECK(world.FindActorByEntityId(entities[index]).IsNull());
    }

    for (usize index = 0; index < expected.count; ++index) {
        const ObjectHandle actor = world.FindActorByEntityId(expected.rows[index].entity);
        REQUIRE(!actor.IsNull());
        CHECK(world.GetEntityId(actor) == expected.rows[index].entity);
        CHECK(SamePlace(LocationOf(world, actor), expected.rows[index].location));
    }

    // 배치를 가리키는 참조는 자기 레벨 인스턴스의 펼친 노드에 이어진다.
    for (const Guid& entity : entities) {
        const Guid instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(entity);
        const ObjectHandle keeperActor = world.FindActorByEntityId(
            DeriveGuid(World::LevelInstanceEntityDomain, instance, keeper));
        REQUIRE(!keeperActor.IsNull());
        CHECK(KeeperSeesItsPart(world, keeperActor, game.ExpandedOf(FirstInstance, instance)));
        // 아무도 가리키지 않는 배치는 셀 Level에서 펼쳐진다.
        auto owner = world.GetActorLevel(game.ExpandedOf(FreeInstance, instance));
        REQUIRE(owner);
        CHECK(owner.Value() != world.MainLevel());
    }

    CHECK(game.streaming->Stats().failedCells == 0);
}

} // namespace rocks::prefab_level_embed_runtime_tests_file
