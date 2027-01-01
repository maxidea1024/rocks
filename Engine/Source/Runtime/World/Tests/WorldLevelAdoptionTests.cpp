#include <Base/InitializerList.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Core/Math/MathUtility.h>
#include <Object/DetachedPath.h>
#include <Object/PropertyPath.h>
#include <Object/EditObjects.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightUnits.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveTypes.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/TriggerBase.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 레벨 편입 시험이다(Docs/Design/EngineRuntime 29절): 저장한 Level 그래프를 같은 World registry로
// 읽어 AdoptLevel — 레코드·소유·부착·수명, 실패 Actor 계수, 거부 조건.
using namespace rocks;
namespace world_level_adoption_tests_file {

namespace {

// 레벨 인스턴스 편입 옵션이다(LevelPackage 6.6절 LevelAdoptOptions).
LevelAdoptOptions InstanceOptions(Guid instance) noexcept {
    LevelAdoptOptions options;
    options.levelInstanceGuid = instance;
    return options;
}

constexpr double AdoptionTolerance = 1.0e-9;

bool NearAdoptionVector(const Vec3d& value, double x, double y, double z) noexcept {
    const bool same = fabs(value.x - x) <= AdoptionTolerance &&
                      fabs(value.y - y) <= AdoptionTolerance &&
                      fabs(value.z - z) <= AdoptionTolerance;
    if (!same) {
        printf("  vector (%g, %g, %g), expected (%g, %g, %g)\n", value.x, value.y, value.z, x, y,
               z);
    }

    return same;
}

struct AdoptionFixture {
    AdoptionFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "Adoption";
        desc.context = {0x41444f50ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AdoptionFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // root에서 저장한 그래프를 이 World registry로 다시 읽는다(편입 전 — 장부 밖).
    Result<RootRef<Object>> SaveAndReload(ObjectHandle root) noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), root);
        if (!bytes) {
            return Result<RootRef<Object>>::Failure(bytes.Error());
        }

        // World registry에 WorldOnly 객체를 읽으려면 바깥 생성 허가가 있어야 한다(LevelPackage
        // 6.7절). 허가는 읽는 동안만 쥔다(편입은 World API다).
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        return LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                               bytes.Value().View(), options);
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // 같은 World에 저장본을 다시 편입하는 시험은 원본이 살아 있어 같은 Entity ID가 겹치므로 레벨
    // 인스턴스로 편입한다(Docs/Design/WorldEditing.ko.md 2.3절). 편입마다 다른 값이다.
    Guid Instance() noexcept {
        return Guid{InstanceGuidHigh, ++instanceCount};
    }

    static constexpr uint64 InstanceGuidHigh = 0x1A57A1CE00000000ull;
    uint64 instanceCount = 0;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// 편입 전 그래프의 handle이다: Actor A(root S1 · 자식 S2), Actor B(root S3).
struct LoadedGraph {
    RootRef<Object> root;
    // 저장한 원본 Level이다(World에 남아 있다).
    ObjectHandle source;
    ObjectHandle level;
    ObjectHandle actorA;
    ObjectHandle actorB;
    ObjectHandle s1;
    ObjectHandle s2;
    ObjectHandle s3;
};

// 원본 Level을 만들어 저장하고 다시 읽는다. 다시 읽은 객체는 장부 밖이다.
bool BuildLoadedGraph(AdoptionFixture& fixture, LoadedGraph& graph) noexcept {
    World& world = *fixture.world;
    auto source = world.CreateLevel("Graph");
    if (!source) {
        return false;
    }

    SpawnParams params;
    params.level = source.Value();
    auto a = world.SpawnActor<Actor>(params);
    auto b = world.SpawnActor<Actor>(params);
    if (!a || !b) {
        return false;
    }

    auto s1 = world.AddComponent<SceneComponent>(a.Value());
    auto s2 = world.AddComponent<SceneComponent>(a.Value());
    auto s3 = world.AddComponent<SceneComponent>(b.Value());
    if (!s1 || !s2 || !s3) {
        return false;
    }

    const bool built =
        world
            .With<Actor>(a.Value(),
                         [&](Actor& actor) noexcept { return actor.SetRootComponent(s1.Value()); })
            .IsOk() &&
        world
            .With<Actor>(b.Value(),
                         [&](Actor& actor) noexcept { return actor.SetRootComponent(s3.Value()); })
            .IsOk() &&
        world
            .With<SceneComponent>(
                s2.Value(), [&](SceneComponent& c) noexcept { return c.AttachTo(s1.Value()); })
            .IsOk();
    if (!built) {
        return false;
    }

    auto reloaded = fixture.SaveAndReload(source.Value());
    if (!reloaded) {
        return false;
    }

    graph.source = source.Value();
    graph.root = Move(reloaded.Value());
    graph.level = graph.root.Handle();
    // 저장 순서는 BFS(Level → actors → components)라 원본과 같은 배열 순서다.
    bool found = world
                     .With<Level>(graph.level,
                                  [&](Level& level) noexcept {
                                      if (level.Actors().Size() != 2) {
                                          return false;
                                      }

                                      graph.actorA = level.Actors()[0];
                                      graph.actorB = level.Actors()[1];
                                      return true;
                                  })
                     .IsOk();
    found = found && world
                         .With<Actor>(graph.actorA,
                                      [&](Actor& actor) noexcept {
                                          graph.s1 = actor.Components()[0];
                                          graph.s2 = actor.Components()[1];
                                      })
                         .IsOk();
    found =
        found && world
                     .With<Actor>(graph.actorB,
                                  [&](Actor& actor) noexcept { graph.s3 = actor.Components()[0]; })
                     .IsOk();
    return found;
}

// 편입되지 않았는지(장부 밖 그대로)다.
bool StillUnadopted(World& world, const LoadedGraph& graph) noexcept {
    bool listed = false;
    world.ForEachLevel(
        [&](ObjectHandle level) noexcept { listed = listed || level == graph.level; });
    return !listed && !world.GetActorState(graph.actorA) && !world.GetActorState(graph.actorB) &&
           !world.GetComponents(graph.actorA, Span<ObjectHandle>());
}

} // namespace

// 29.2절: 저장 → 다시 읽기 → 편입하면 Spawn한 Level처럼 레코드·소유·부착·수명이 맞는다.
TEST(LevelAdoption_RoundTripMatchesSpawnedLevel) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Source");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();

    // Actor + root SceneComponent(100, 0, 0) + 자식 SceneComponent 상대 (0, 50, 0).
    auto holder = world.SpawnActor<Actor>(params);
    REQUIRE(holder);
    auto parent = world.AddComponent<SceneComponent>(holder.Value());
    auto child = world.AddComponent<SceneComponent>(holder.Value());
    REQUIRE(parent && child);
    REQUIRE(world.With<Actor>(holder.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(parent.Value());
    }));
    REQUIRE(world.With<SceneComponent>(parent.Value(), [](SceneComponent& c) noexcept {
        return c.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& c) noexcept {
        if (auto attached = c.AttachTo(parent.Value()); !attached) {
            return attached;
        }

        return c.SetRelativeLocation(Vec3d(0.0, 50.0, 0.0));
    }));
    // Actor 마커 셋(WorldSettings 3.4.1절)은 편입 뒤 장부 사본과 맞는다.
    REQUIRE(world.With<Actor>(holder.Value(), [](Actor& actor) noexcept {
        if (auto hidden = actor.SetActorHiddenInGame(true); !hidden) {
            return hidden;
        }

        if (auto collision = actor.SetActorEnableCollision(false); !collision) {
            return collision;
        }

        return actor.SetLifeSpan(30.0);
    }));
    auto zone = world.SpawnActor<TriggerBox>(params);
    REQUIRE(zone);

    auto reloaded = fixture.SaveAndReload(source.Value());
    REQUIRE(reloaded);
    const ObjectHandle loadedLevel = reloaded.Value().Handle();
    CHECK(loadedLevel != source.Value());
    auto adopted = world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(fixture.Instance()));
    REQUIRE(adopted);
    CHECK(adopted.Value().level == loadedLevel);
    CHECK(adopted.Value().actors == 2 && adopted.Value().failedActors == 0);
    CHECK(adopted.Value().droppedEntries == 0);

    // Level 레코드: 이 World의 Level이고 Spawn할 수 있다.
    bool listed = false;
    world.ForEachLevel(
        [&](ObjectHandle level) noexcept { listed = listed || level == loadedLevel; });
    CHECK(listed);
    SpawnParams into;
    into.level = loadedLevel;
    CHECK(world.SpawnActor<Actor>(into));

    // Actor 레코드·소유·수명.
    ObjectHandle loadedHolder;
    ObjectHandle loadedZone;
    REQUIRE(world.With<Level>(loadedLevel, [&](Level& level) noexcept {
        CHECK(level.Actors().Size() == 3);
        for (const ObjectHandle actor : level.Actors()) {
            if (world.With<TriggerBox>(actor, [](TriggerBox&) noexcept {})) {
                loadedZone = actor;
            } else if (fixture.RootOf(actor) != ObjectHandle{}) {
                loadedHolder = actor;
            }
        }
    }));
    REQUIRE(!loadedHolder.IsNull() && !loadedZone.IsNull());
    for (const ObjectHandle actor : {loadedHolder, loadedZone}) {
        auto state = world.GetActorState(actor);
        CHECK(state && state.Value() == ActorState::Initialized);
    }

    CHECK(world.IsActorHiddenInGame(loadedHolder));
    CHECK(!world.IsActorCollisionEnabled(loadedHolder));
    CHECK(!world.IsActorHiddenInGame(loadedZone) && world.IsActorCollisionEnabled(loadedZone));
    // 시작 전 initialLifeSpan을 가진 Actor는 원본과 편입본 둘이다.
    CHECK(world.Stats().pendingLifeSpans == 2);

    ObjectHandle components[4];
    auto count = world.GetComponents(loadedHolder, Span<ObjectHandle>(components, 4));
    REQUIRE(count && count.Value() == 2);
    const ObjectHandle loadedParent = fixture.RootOf(loadedHolder);
    const ObjectHandle loadedChild = components[0] == loadedParent ? components[1] : components[0];
    for (const ObjectHandle component : {loadedParent, loadedChild}) {
        auto state = world.GetComponentState(component);
        CHECK(state && state.Value() == ComponentState::Initialized);
    }

    // 부착 재구성: 부모·자식 목록·월드 위치.
    CHECK(world.With<SceneComponent>(loadedChild, [&](SceneComponent& c) noexcept {
        CHECK(c.Parent() == loadedParent);
        CHECK(NearAdoptionVector(c.WorldLocation(), 100.0, 50.0, 0.0));
    }));
    CHECK(world.With<SceneComponent>(loadedParent, [&](SceneComponent& c) noexcept {
        REQUIRE(c.Children().Size() == 1);
        CHECK(c.Children()[0] == loadedChild);
    }));
    // 부모를 옮기면 자식도 따라간다(계층이 살아 있다).
    REQUIRE(world.With<SceneComponent>(loadedParent, [](SceneComponent& c) noexcept {
        return c.SetRelativeLocation(Vec3d(0.0, 0.0, 10.0));
    }));
    CHECK(world.With<SceneComponent>(loadedChild, [](SceneComponent& c) noexcept {
        CHECK(NearAdoptionVector(c.WorldLocation(), 0.0, 50.0, 10.0));
    }));

    // 엔진 Actor의 저장 root를 재사용한다(TriggerBox — 같은 타입 root, profile 그대로).
    CHECK(world.With<BoxComponent>(fixture.RootOf(loadedZone), [](BoxComponent& box) noexcept {
        CHECK(box.CollisionProfileName() == StringView("Trigger"));
    }));
    ObjectHandle zoneComponents[2];
    auto zoneCount = world.GetComponents(loadedZone, Span<ObjectHandle>(zoneComponents, 2));
    CHECK(zoneCount && zoneCount.Value() == 1);

    // 시작·정리: BeginPlay가 시작하고 DestroyLevel이 정리한다.
    REQUIRE(world.BeginPlay());
    auto playing = world.GetActorState(loadedHolder);
    CHECK(playing && playing.Value() == ActorState::Playing);
    CHECK(world.Stats().pendingLifeSpans == 2);
    REQUIRE(world.DestroyLevel(loadedLevel));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!world.GetActorState(loadedHolder));
    REQUIRE(world.Shutdown());
}

// 29.2절 6: FinishSpawning이 실패한 Actor(잘못된 Tick 설정의 광원)는 정리하고 계속한다.
TEST(LevelAdoption_FailedActorIsCountedAndRemoved) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Broken");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto broken = world.SpawnActor<PointLight>(params);
    auto healthy = world.SpawnActor<PointLight>(params);
    REQUIRE(broken && healthy);

    // 다시 읽은 첫 Actor의 Tick 간격을 음수로 만든다(FinishSpawning이 InvalidArgument로 거부한다).
    auto reloaded = fixture.SaveAndReload(source.Value());
    REQUIRE(reloaded);
    auto first = world.With<Level>(reloaded.Value().Handle(),
                                   [](Level& level) noexcept { return level.Actors()[0]; });
    REQUIRE(first);
    REQUIRE(detail::LevelGraphTestAccess::SetTickInterval(world, first.Value(), -1.0));
    auto adopted = world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(fixture.Instance()));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 2);
    CHECK(adopted.Value().failedActors == 1);
    uint32 alive = 0;
    REQUIRE(world.With<Level>(adopted.Value().level, [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.Actors()) {
            auto state = world.GetActorState(actor);
            if (state && state.Value() == ActorState::Initialized) {
                ++alive;
                CHECK(world.With<PointLightComponent>(fixture.RootOf(actor),
                                                      [](PointLightComponent&) noexcept {}));
            }
        }
    }));
    CHECK(alive == 1);
    REQUIRE(world.Shutdown());
}

// 29.2절 1: Created World·Level이 아닌 루트·이미 편입한 Level은 거부하고 아무것도 바꾸지 않는다.
TEST(LevelAdoption_RejectsInvalidRoots) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Source");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(actor);
    auto scene = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(scene);

    // Level이 아닌 루트(Actor에서 저장한 그래프).
    auto notLevel = fixture.SaveAndReload(actor.Value());
    REQUIRE(notLevel);
    const ObjectHandle loadedActor = notLevel.Value().Handle();
    auto mismatched = world.AdoptLevel(Move(notLevel.Value()), InstanceOptions(fixture.Instance()));
    CHECK(!mismatched && mismatched.Error() == ErrorCode::TypeMismatch);
    CHECK(!world.GetActorState(loadedActor));

    // 이미 장부에 있는 Level(만든 Level 자체).
    auto pinned = world.Objects().TryPin<Object>(world.Access(), source.Value());
    REQUIRE(pinned);
    auto duplicate = world.AdoptLevel(Move(pinned.Value()), InstanceOptions(fixture.Instance()));
    CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);

    // 한 번 편입한 Level을 다시 편입할 수 없다.
    auto reloaded = fixture.SaveAndReload(source.Value());
    REQUIRE(reloaded);
    const ObjectHandle loadedLevel = reloaded.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(fixture.Instance())));
    auto again = world.Objects().TryPin<Object>(world.Access(), loadedLevel);
    REQUIRE(again);
    auto twice = world.AdoptLevel(Move(again.Value()), InstanceOptions(fixture.Instance()));
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.Shutdown());

    // 초기화하지 않은 World는 편입하지 않는다.
    AdoptionFixture created;
    REQUIRE(created.registered);
    RootRef<Object> empty;
    auto early = created.world->AdoptLevel(Move(empty), InstanceOptions(created.Instance()));
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
}

// 29.2절 3: null 원소·root 밖을 순서를 지키며 정리하고, 정리 뒤 위치로 파괴 경로가 맞는다.
TEST(LevelAdoption_CleansNullsAndOutsideRoot) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LoadedGraph graph;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    using Access = detail::LevelGraphTestAccess;
    // Level 앞쪽에 null을 끼우려고 끝에 null을 둔 뒤 B 앞에도 null이 오게 한다: [A, B, null].
    REQUIRE(Access::AppendActor(world, graph.level, ObjectHandle{}));
    // A components에 null, B root를 A의 S2(B components 밖)로.
    REQUIRE(Access::AppendComponent(world, graph.actorA, ObjectHandle{}));
    REQUIRE(Access::SetRoot(world, graph.actorB, graph.s2));

    auto adopted = world.AdoptLevel(Move(graph.root), InstanceOptions(fixture.Instance()));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 2 && adopted.Value().failedActors == 0);
    // 빈 원소 둘은 잃는 값이 없고, 목록 밖의 root만 끊은 연결이다.
    CHECK(adopted.Value().droppedEntries == 3 && adopted.Value().brokenLinks == 1);
    CHECK(world.With<Level>(graph.level,
                            [](Level& level) noexcept { CHECK(level.Actors().Size() == 2); }));
    ObjectHandle components[4];
    auto count = world.GetComponents(graph.actorA, Span<ObjectHandle>(components, 4));
    CHECK(count && count.Value() == 2);
    CHECK(components[0] == graph.s1 && components[1] == graph.s2);
    CHECK(fixture.RootOf(graph.actorB).IsNull());
    CHECK(fixture.RootOf(graph.actorA) == graph.s1);
    // 앞 Actor를 지워도(바꿔 떼기 위치 갱신) Fatal 없이 정리된다.
    REQUIRE(world.DestroyActor(graph.actorA));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!world.GetActorState(graph.actorA));
    auto remaining = world.GetActorState(graph.actorB);
    CHECK(remaining && remaining.Value() != ActorState::PendingDestroy);
    REQUIRE(world.DestroyActor(graph.actorB));
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(world.Shutdown());
}

// 29.2절 2·5: 다른 Actor Component에 붙은 부착은 다시 만들고, 이 Level 밖 부모·Mobility 위반은
// 끊으며, 부모 없이 남은 socket은 비운다.
TEST(LevelAdoption_AttachmentRulesOnLoad) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LoadedGraph graph;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    using Access = detail::LevelGraphTestAccess;
    // B의 root S3를 A의 S2에 붙인다(다른 Actor의 Component — 유효).
    REQUIRE(Access::SetAttachParent(world, graph.s3, graph.s2, "Grip"));
    // 장부 안(다른 Level) Component를 부모로 가리키게 만든 손상: S2의 부모를 바깥 Component로.
    auto outsider = world.SpawnActor<Actor>();
    REQUIRE(outsider);
    auto outsiderScene = world.AddComponent<SceneComponent>(outsider.Value());
    REQUIRE(outsiderScene);
    REQUIRE(Access::SetAttachParent(world, graph.s2, outsiderScene.Value(), ""));

    auto adopted = world.AdoptLevel(Move(graph.root), InstanceOptions(fixture.Instance()));
    REQUIRE(adopted);
    CHECK(adopted.Value().droppedEntries == 1 && adopted.Value().brokenLinks == 1);
    CHECK(world.With<SceneComponent>(graph.s3, [&](SceneComponent& c) noexcept {
        CHECK(c.Parent() == graph.s2);
        CHECK(c.AttachSocketName() == StringView("Grip"));
    }));
    CHECK(world.With<SceneComponent>(graph.s2, [&](SceneComponent& c) noexcept {
        CHECK(c.Parent().IsNull());
        CHECK(c.Children().Size() == 1 && c.Children()[0] == graph.s3);
    }));
    CHECK(world.With<SceneComponent>(
        outsiderScene.Value(), [](SceneComponent& c) noexcept { CHECK(c.Children().IsEmpty()); }));
    REQUIRE(world.Shutdown());

    // Static 자식이 Movable 부모에 붙은 데이터는 끊고, 부모 없는 socket은 비운다.
    AdoptionFixture second;
    REQUIRE(second.registered);
    World& other = *second.world;
    REQUIRE(other.Initialize());
    LoadedGraph mobility;
    REQUIRE(BuildLoadedGraph(second, mobility));
    REQUIRE(other.With<SceneComponent>(
        mobility.s2, [](SceneComponent& c) noexcept { c.SetMobility(ComponentMobility::Static); }));
    REQUIRE(Access::SetAttachParent(other, mobility.s3, ObjectHandle{}, "Stray"));
    auto moved = other.AdoptLevel(Move(mobility.root), InstanceOptions(second.Instance()));
    REQUIRE(moved);
    CHECK(moved.Value().droppedEntries == 1 && moved.Value().brokenLinks == 1);
    CHECK(other.With<SceneComponent>(
        mobility.s2, [](SceneComponent& c) noexcept { CHECK(c.Parent().IsNull()); }));
    CHECK(other.With<SceneComponent>(
        mobility.s3, [](SceneComponent& c) noexcept { CHECK(c.AttachSocketName().IsEmpty()); }));
    REQUIRE(other.Shutdown());
}

// 29.2절 2: 손상된 그래프(중복 Actor·같은 Actor 목록에 두 번 든 Component·Outer가 다른 Actor인
// Component(Docs/Design/Prefab 10.7절)·잘못된 Transform·부착 순환)는 거부하고 아무것도 바꾸지
// 않는다.
TEST(LevelAdoption_RejectsCorruptGraphsUnchanged) {
    using Access = detail::LevelGraphTestAccess;
    enum class Corruption {
        DuplicateActor,
        DuplicateComponent,
        ForeignComponent,
        InvalidTransform,
        Cycle
    };
    for (Corruption corruption :
         {Corruption::DuplicateActor, Corruption::DuplicateComponent, Corruption::ForeignComponent,
          Corruption::InvalidTransform, Corruption::Cycle}) {
        AdoptionFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        LoadedGraph graph;
        REQUIRE(BuildLoadedGraph(fixture, graph));
        switch (corruption) {
        case Corruption::DuplicateActor:
            REQUIRE(Access::AppendActor(world, graph.level, graph.actorA));
            break;
        case Corruption::DuplicateComponent:
            REQUIRE(Access::AppendComponent(world, graph.actorA, graph.s1));
            break;
        case Corruption::ForeignComponent:
            REQUIRE(Access::AppendComponent(world, graph.actorB, graph.s1));
            break;
        case Corruption::InvalidTransform: {
            Transform broken;
            broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
            REQUIRE(Access::SetRelative(world, graph.s3, broken));
            break;
        }
        case Corruption::Cycle:
            REQUIRE(Access::SetAttachParent(world, graph.s1, graph.s2, ""));
            break;
        }

        // 거부 뒤에도 그래프를 살펴보려고 루트를 하나 더 잡아 둔다.
        auto keep = world.Objects().TryPin<Object>(world.Access(), graph.level);
        REQUIRE(keep);
        auto adopted = world.AdoptLevel(Move(graph.root), InstanceOptions(fixture.Instance()));
        CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
        CHECK(StillUnadopted(world, graph));
        CHECK(world.With<Level>(graph.level, [&](Level& level) noexcept {
            CHECK(level.Actors().Size() == (corruption == Corruption::DuplicateActor ? 3u : 2u));
        }));
        keep.Value().Reset();
        REQUIRE(world.Shutdown());
    }
}

// 29.2절 1·6: Playing 중에도 편입하고, 편입한 Actor는 다음 Tick에 시작한다.
TEST(LevelAdoption_WhilePlaying) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LoadedGraph graph;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    REQUIRE(world.BeginPlay());
    auto adopted = world.AdoptLevel(Move(graph.root), InstanceOptions(fixture.Instance()));
    REQUIRE(adopted);
    auto initialized = world.GetActorState(graph.actorA);
    CHECK(initialized && initialized.Value() == ActorState::Initialized);
    REQUIRE(world.Tick(1.0 / 60.0));
    auto playing = world.GetActorState(graph.actorA);
    CHECK(playing && playing.Value() == ActorState::Playing);
    auto component = world.GetComponentState(graph.s2);
    CHECK(component && component.Value() == ComponentState::Playing);
    REQUIRE(world.Shutdown());
}

namespace {

// Tick 안 편입 시도 기록이다(엔진 단계 콜백 — 15.4절 ERD169).
struct StreamingAttempt {
    static Result<void> Adopt(World& world, const TickContext& context, void* user) noexcept {
        auto* attempt = static_cast<StreamingAttempt*>(user);
        ++attempt->calls;
        attempt->phase = context.phase;
        attempt->allowed = world.CanAdoptLevelNow();
        if (!attempt->root.Handle().IsNull()) {
            auto adopted =
                world.AdoptLevel(Move(attempt->root), InstanceOptions(attempt->instance));
            attempt->error = adopted ? ErrorCode::None : adopted.Error();
            if (adopted) {
                attempt->level = adopted.Value().level;
            }
        }

        return Result<void>::Success();
    }

    RootRef<Object> root;
    Guid instance{};
    uint32 calls = 0;
    TickPhase phase = TickPhase::PrePhysics;
    bool allowed = false;
    ErrorCode error = ErrorCode::None;
    ObjectHandle level{};
};

} // namespace

// 15.4절 ERD169: Tick 안 편입은 LevelStreaming 엔진 단계 콜백 안에서만 받는다(UE가 World Tick 뒤
// UpdateLevelStreaming으로 편입하는 자리). 다른 엔진 단계(TickableSubsystems) 안은 Busy이고
// 그래프는 장부 밖에 남는다(29.2절 — 실패면 RootRef는 놓인다). LevelStreaming은 PreRender 문맥이고
// pause 중에도 돈다. 편입한 Actor는 다음 프레임 시작 처리에서 시작한다. Tick 밖은
// CanAdoptLevelNow가 참이다. 덤프는 자리를 적는다.
TEST(LevelAdoption_LevelStreamingStageAllowsAdoption) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LoadedGraph graph;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    LoadedGraph second;
    REQUIRE(BuildLoadedGraph(fixture, second));
    REQUIRE(world.BeginPlay());
    CHECK(world.CanAdoptLevelNow());

    StreamingAttempt early;
    early.root = Move(graph.root);
    early.instance = fixture.Instance();
    REQUIRE(
        world.SetEngineStage(EngineStage::TickableSubsystems, &StreamingAttempt::Adopt, &early));
    REQUIRE(world.Tick(1.0 / 60.0));
    world.ClearEngineStage(EngineStage::TickableSubsystems);
    CHECK(early.calls == 1 && !early.allowed && early.error == ErrorCode::Busy);
    CHECK(early.level.IsNull() && early.root.Handle().IsNull());
    CHECK(StillUnadopted(world, graph));

    StreamingAttempt streaming;
    streaming.root = Move(second.root);
    streaming.instance = fixture.Instance();
    REQUIRE(
        world.SetEngineStage(EngineStage::LevelStreaming, &StreamingAttempt::Adopt, &streaming));
    world.SetPaused(true);
    REQUIRE(world.Tick(1.0 / 60.0));
    world.SetPaused(false);
    CHECK(streaming.calls == 1 && streaming.allowed && streaming.error == ErrorCode::None);
    CHECK(streaming.phase == TickPhase::PreRender);
    REQUIRE(!streaming.level.IsNull());
    CHECK(world.HasLevel(streaming.level));
    auto adoptedState = world.GetActorState(second.actorA);
    CHECK(adoptedState && adoptedState.Value() == ActorState::Initialized);
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(streaming.calls == 2);
    auto playing = world.GetActorState(second.actorA);
    CHECK(playing && playing.Value() == ActorState::Playing);
    CHECK(world.CanAdoptLevelNow());

    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(text.View().Contains(
        StringView("[engine stage LevelStreaming after script frame end registered]"),
        StringComparison::CaseSensitive));
    CHECK(StringView(EngineStageName(EngineStage::LevelStreaming)) == StringView("LevelStreaming"));
    world.ClearEngineStage(EngineStage::LevelStreaming);
    REQUIRE(world.Shutdown());
}

namespace {

// 레벨 listener 기록이다(알림 때 Actor 상태·조명 자료 id·listener 안 추가·제거 결과도 적는다).
struct LevelEvents {
    static void Record(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept {
        auto* events = static_cast<LevelEvents*>(owner);
        if (change == LevelChange::Adopted) {
            ++events->adopted;
        } else if (change == LevelChange::Removing) {
            ++events->removing;
        } else if (change == LevelChange::AdoptionFinished) {
            ++events->finished;
            const auto nested = world.NotifyLevelAdoptionFinished(level);
            events->finishBusy = !nested && nested.Error() == ErrorCode::Busy;
        } else {
            ++events->lightingChanged;
            const auto nested = world.SetLevelLightingData(level, AssetId{});
            events->setBusy = !nested && nested.Error() == ErrorCode::Busy;
        }

        events->level = level;
        auto state = world.GetActorState(events->watched);
        events->watchedState = state ? state.Value() : ActorState::PendingDestroy;
        auto lighting = world.GetLevelLightingData(level);
        events->lighting = lighting ? lighting.Value() : AssetId{};
        auto pending = world.IsLevelPendingDestroy(level);
        events->pendingDestroy = pending && pending.Value();
        auto added = world.AddLevelListener(&Record, nullptr);
        events->addBusy = !added && added.Error() == ErrorCode::Busy;
        auto removed = world.RemoveLevelListener(&Record, owner);
        events->removeBusy = !removed && removed.Error() == ErrorCode::Busy;
        auto destroyed = world.DestroyLevel(level);
        events->destroyBusy = !destroyed && destroyed.Error() == ErrorCode::Busy;
    }

    uint32 adopted = 0;
    uint32 removing = 0;
    uint32 lightingChanged = 0;
    uint32 finished = 0;
    bool setBusy = false;
    bool finishBusy = false;
    ObjectHandle level;
    ObjectHandle watched;
    ActorState watchedState = ActorState::PendingDestroy;
    AssetId lighting;
    bool pendingDestroy = false;
    bool addBusy = false;
    bool removeBusy = false;
    bool destroyBusy = false;
};

constexpr uint64 LightingDataIdHigh = 0x1167D47A00000001ull;
constexpr AssetId LevelLightingId{Guid{LightingDataIdHigh, 1}};

} // namespace

// Docs/Design/Ignis 14.6.6절: 레벨 listener는 편입 확정 뒤·Actor 시작 앞(Adopted)과 첫 파괴 요청
// (Removing)에서 한 번씩 불리고, CreateLevel·Shutdown 정리는 알리지 않는다(CreateLevel로 만든
// Level의 파괴도 — Removing은 Adopted를 받은 Level만). listener 안의 DestroyLevel은 Busy다. 편입
// 옵션의 조명 자료 id는 Level 레코드에 남아 GetLevelLightingData로 돌아온다. Removing 때부터
// IsLevelPendingDestroy가 참이다(14.6.8절 — 훑는 쪽이 건너뛴다).
TEST(LevelAdoption_LevelListenerAndLightingData) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LevelEvents events;
    CHECK(world.AddLevelListener(nullptr, &events).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.AddLevelListener(&LevelEvents::Record, &events));
    CHECK(world.AddLevelListener(&LevelEvents::Record, &events).Error() ==
          ErrorCode::AlreadyExists);

    // 원본 Level은 CreateLevel이라 알림이 없고 조명 자료가 비었다.
    LoadedGraph graph;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    CHECK(events.adopted == 0);
    LoadedGraph other;
    REQUIRE(BuildLoadedGraph(fixture, other));
    REQUIRE(world.BeginPlay());

    LevelAdoptOptions options = InstanceOptions(fixture.Instance());
    options.lightingData = LevelLightingId;
    events.watched = graph.actorA;
    REQUIRE(world.AdoptLevel(Move(graph.root), Move(options)));
    CHECK(events.adopted == 1);
    CHECK(events.removing == 0);
    CHECK(events.level == graph.level);
    // Actor 시작 앞이다(편입은 확정 — 조명 자료 id가 이미 보인다).
    CHECK(events.watchedState == ActorState::Constructed);
    CHECK(events.lighting == LevelLightingId);
    CHECK(!events.pendingDestroy);
    CHECK(events.addBusy);
    CHECK(events.removeBusy);
    CHECK(events.destroyBusy);
    CHECK(world.HasActor(graph.actorA));
    auto lighting = world.GetLevelLightingData(graph.level);
    CHECK(lighting && lighting.Value() == LevelLightingId);
    auto alive = world.IsLevelPendingDestroy(graph.level);
    CHECK(alive && !alive.Value());

    events.watched = other.actorA;
    REQUIRE(world.AdoptLevel(Move(other.root), InstanceOptions(fixture.Instance())));
    CHECK(events.adopted == 2);
    CHECK(events.lighting.IsNull());
    auto none = world.GetLevelLightingData(other.level);
    CHECK(none && none.Value().IsNull());

    // 첫 파괴 요청에서 한 번, Actor 파괴를 넣기 전이다.
    events.watched = graph.actorA;
    REQUIRE(world.DestroyLevel(graph.level));
    CHECK(events.removing == 1);
    CHECK(events.level == graph.level);
    CHECK(events.watchedState == ActorState::Initialized);
    CHECK(events.pendingDestroy);
    CHECK(events.destroyBusy);
    auto pending = world.IsLevelPendingDestroy(graph.level);
    CHECK(pending && pending.Value());
    REQUIRE(world.DestroyLevel(graph.level));
    CHECK(events.removing == 1);

    // CreateLevel로 만든 Level은 Adopted를 받지 않았으므로 파괴도 알리지 않는다.
    auto plain = world.CreateLevel("Plain");
    REQUIRE(plain);
    REQUIRE(world.DestroyLevel(plain.Value()));
    CHECK(events.removing == 1);
    REQUIRE(world.Settle());
    CHECK(world.GetLevelLightingData(graph.level).Error() == ErrorCode::StaleHandle);
    CHECK(world.IsLevelPendingDestroy(graph.level).Error() == ErrorCode::StaleHandle);

    // Shutdown 정리는 알리지 않는다.
    REQUIRE(world.Shutdown());
    CHECK(events.removing == 1);
    REQUIRE(world.RemoveLevelListener(&LevelEvents::Record, &events));
    CHECK(world.RemoveLevelListener(&LevelEvents::Record, &events).Error() == ErrorCode::NotFound);
}

// 조명 자료를 바꾸면 Level은 그대로인 채 LightingDataChanged만 온다(Docs/Design/Ignis 14.16.3절).
// 같은 id도 알린다. 자기 자료를 가질 수 없는 Level은 거부한다.
TEST(LevelAdoption_SetLevelLightingData) {
    constexpr AssetId Rebaked{Guid{LightingDataIdHigh, 2}};
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LevelEvents events;
    REQUIRE(world.AddLevelListener(&LevelEvents::Record, &events));
    LoadedGraph graph;
    LoadedGraph instance;
    LoadedGraph cell;
    REQUIRE(BuildLoadedGraph(fixture, graph));
    REQUIRE(BuildLoadedGraph(fixture, instance));
    REQUIRE(BuildLoadedGraph(fixture, cell));
    // 단독·셀 편입은 Entity ID가 원본과 같으므로 원본을 먼저 지운다.
    REQUIRE((world.DestroyLevel(graph.source) && world.DestroyLevel(cell.source)));
    events.removing = 0;
    REQUIRE(world.AdoptLevel(Move(graph.root), LevelAdoptOptions{}));
    REQUIRE(world.AdoptLevel(Move(instance.root), InstanceOptions(fixture.Instance())));
    LevelAdoptOptions cellOptions;
    cellOptions.levelAsset = LevelLightingId;
    cellOptions.streamingCell = 0;
    REQUIRE(world.AdoptLevel(Move(cell.root), Move(cellOptions)));
    REQUIRE(events.adopted == 3);

    REQUIRE(world.SetLevelLightingData(graph.level, Rebaked));
    CHECK((events.lightingChanged == 1 && events.level == graph.level));
    CHECK((events.lighting == Rebaked && !events.pendingDestroy && events.setBusy));
    REQUIRE(world.SetLevelLightingData(graph.level, Rebaked));
    CHECK(events.lightingChanged == 2);
    REQUIRE(world.SetLevelLightingData(graph.level, AssetId{}));
    CHECK((events.lightingChanged == 3 && events.lighting.IsNull()));

    auto plain = world.CreateLevel("Plain");
    REQUIRE(plain);
    for (const ObjectHandle level : {instance.level, cell.level, plain.Value()}) {
        CHECK(world.SetLevelLightingData(level, Rebaked).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(world.SetLevelLightingData(ObjectHandle{}, Rebaked).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.DestroyLevel(graph.level));
    CHECK(world.SetLevelLightingData(graph.level, Rebaked).Error() == ErrorCode::Destroyed);
    CHECK((events.lightingChanged == 3 && events.removing == 1));
    REQUIRE(world.Shutdown());
    REQUIRE(world.RemoveLevelListener(&LevelEvents::Record, &events));
}

// 편입이 끝났다는 알림은 부른 쪽이 정한 때에 Level마다 한 번 온다(Docs/Design/WorldStreaming
// 4.10절). AdoptLevel은 스스로 알리지 않는다. 파괴를 요청한 Level과 Adopted를 받지 않은 Level은
// 거부하고 알리지 않는다.
TEST(LevelAdoption_NotifiesAdoptionFinishedOnce) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    LevelEvents events;
    REQUIRE(world.AddLevelListener(&LevelEvents::Record, &events));
    LoadedGraph kept;
    LoadedGraph removed;
    REQUIRE(BuildLoadedGraph(fixture, kept));
    REQUIRE(BuildLoadedGraph(fixture, removed));
    REQUIRE(world.AdoptLevel(Move(kept.root), InstanceOptions(fixture.Instance())));
    REQUIRE(world.AdoptLevel(Move(removed.root), InstanceOptions(fixture.Instance())));
    CHECK((events.adopted == 2 && events.finished == 0));

    events.watched = kept.actorA;
    REQUIRE(world.NotifyLevelAdoptionFinished(kept.level));
    CHECK((events.finished == 1 && events.level == kept.level));
    CHECK(events.watchedState == ActorState::Initialized);
    CHECK((events.finishBusy && events.destroyBusy && events.addBusy && events.removeBusy));
    CHECK(world.NotifyLevelAdoptionFinished(kept.level).Error() == ErrorCode::AlreadyExists);

    REQUIRE(world.DestroyLevel(removed.level));
    CHECK(world.NotifyLevelAdoptionFinished(removed.level).Error() == ErrorCode::Destroyed);
    REQUIRE(world.Settle());
    CHECK(world.NotifyLevelAdoptionFinished(removed.level).Error() == ErrorCode::StaleHandle);

    auto plain = world.CreateLevel("Plain");
    REQUIRE(plain);
    CHECK(world.NotifyLevelAdoptionFinished(plain.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.NotifyLevelAdoptionFinished(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
    CHECK((events.finished == 1 && events.lightingChanged == 0));
    REQUIRE(world.Shutdown());
    REQUIRE(world.RemoveLevelListener(&LevelEvents::Record, &events));
}

// 영속 Entity ID(Docs/Design/WorldEditing.ko.md 2.2·2.3절): Spawn 발급·이어받기, 살아 있는 값과
// 겹친 이어받기 거부, 파괴 요청 때 색인에서 빠져 같은 값으로 다시 만들 수 있음.
TEST(EntityId_SpawnIssuesInheritsAndForgetsOnDestroyRequest) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto first = world.SpawnActor<Actor>();
    auto second = world.SpawnActor<Actor>();
    REQUIRE(first && second);
    Guid firstGuid;
    Guid secondGuid;
    REQUIRE(world.With<Actor>(first.Value(),
                              [&](Actor& a) noexcept { firstGuid = a.GetEntityGuid(); }));
    REQUIRE(world.With<Actor>(second.Value(),
                              [&](Actor& a) noexcept { secondGuid = a.GetEntityGuid(); }));
    CHECK(!(firstGuid == Guid{}) && !(firstGuid == secondGuid));
    CHECK(world.GetEntityId(first.Value()) == firstGuid);
    CHECK(world.FindActorByEntityId(firstGuid) == first.Value());
    CHECK(world.FindActorByEntityId(Guid{}).IsNull());

    SpawnParams inherit;
    inherit.entityGuid = firstGuid;
    auto clash = world.SpawnActor<Actor>(inherit);
    CHECK(!clash && clash.Error() == ErrorCode::AlreadyExists);

    // 파괴는 프레임 끝까지 미뤄지지만 색인에서는 요청 때 빠진다 — 같은 값으로 바로 다시 만든다.
    REQUIRE(world.DestroyActor(first.Value()));
    CHECK(world.FindActorByEntityId(firstGuid).IsNull());
    auto revived = world.SpawnActor<Actor>(inherit);
    REQUIRE(revived);
    CHECK(world.FindActorByEntityId(firstGuid) == revived.Value());
    REQUIRE(world.With<Actor>(revived.Value(),
                              [&](Actor& a) noexcept { CHECK(a.GetEntityGuid() == firstGuid); }));
    // 옛 Actor의 정리가 새 Actor의 항목을 지우지 않는다.
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(world.FindActorByEntityId(firstGuid) == revived.Value());
    REQUIRE(world.Shutdown());
}

// 편입(2.3절): 저장 값이 그래프 왕복에 남고, 인스턴스 Guid 없이 원본이 살아 있는 World에 다시
// 편입하면 AlreadyExists, 인스턴스로 편입하면 결합 값으로 찾는다. 값 없음은 CorruptData, Level 안
// 겹침은 AlreadyExists이고 둘 다 아무것도 바꾸지 않는다.
TEST(EntityId_AdoptionKeepsChecksAndCombinesInstanceIds) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Ids");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto a = world.SpawnActor<Actor>(params);
    auto b = world.SpawnActor<Actor>(params);
    REQUIRE(a && b);
    const Guid aGuid = world.GetEntityId(a.Value());
    const Guid bGuid = world.GetEntityId(b.Value());

    auto loadedActors = [&](ObjectHandle level, ObjectHandle(&out)[2]) noexcept {
        return world.With<Level>(level, [&](Level& value) noexcept {
            out[0] = value.Actors()[0];
            out[1] = value.Actors()[1];
        });
    };

    // 인스턴스 없이 다시 편입 — 원본과 겹친다.
    auto same = fixture.SaveAndReload(source.Value());
    REQUIRE(same);
    ObjectHandle sameActors[2];
    REQUIRE(loadedActors(same.Value().Handle(), sameActors));
    REQUIRE(world.With<Actor>(sameActors[0],
                              [&](Actor& v) noexcept { CHECK(v.GetEntityGuid() == aGuid); }));
    auto clash = world.AdoptLevel(Move(same.Value()));
    CHECK(!clash && clash.Error() == ErrorCode::AlreadyExists);
    CHECK(world.FindActorByEntityId(aGuid) == a.Value());

    // 값 없음과 Level 안 겹침.
    auto missing = fixture.SaveAndReload(source.Value());
    REQUIRE(missing);
    ObjectHandle missingActors[2];
    REQUIRE(loadedActors(missing.Value().Handle(), missingActors));
    REQUIRE(detail::LevelGraphTestAccess::SetEntityGuid(world, missingActors[1], Guid{}));
    auto corrupt = world.AdoptLevel(Move(missing.Value()), InstanceOptions(fixture.Instance()));
    CHECK(!corrupt && corrupt.Error() == ErrorCode::CorruptData);

    auto repeated = fixture.SaveAndReload(source.Value());
    REQUIRE(repeated);
    ObjectHandle repeatedActors[2];
    REQUIRE(loadedActors(repeated.Value().Handle(), repeatedActors));
    REQUIRE(detail::LevelGraphTestAccess::SetEntityGuid(world, repeatedActors[1], aGuid));
    auto doubled = world.AdoptLevel(Move(repeated.Value()), InstanceOptions(fixture.Instance()));
    CHECK(!doubled && doubled.Error() == ErrorCode::AlreadyExists);

    // 인스턴스 둘로 같은 Level을 두 번 편입한다.
    const Guid firstInstance = fixture.Instance();
    const Guid secondInstance = fixture.Instance();
    ObjectHandle placed[2][2];
    const Guid instances[2] = {firstInstance, secondInstance};
    for (usize copy = 0; copy < 2; ++copy) {
        auto reloaded = fixture.SaveAndReload(source.Value());
        REQUIRE(reloaded);
        REQUIRE(loadedActors(reloaded.Value().Handle(), placed[copy]));
        REQUIRE(world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(instances[copy])));
    }

    for (usize copy = 0; copy < 2; ++copy) {
        const Guid aId = DeriveGuid(World::LevelInstanceEntityDomain, instances[copy], aGuid);
        const Guid bId = DeriveGuid(World::LevelInstanceEntityDomain, instances[copy], bGuid);
        CHECK(world.GetEntityId(placed[copy][0]) == aId);
        CHECK(world.FindActorByEntityId(aId) == placed[copy][0]);
        CHECK(world.FindActorByEntityId(bId) == placed[copy][1]);
        REQUIRE(world.With<Actor>(placed[copy][0],
                                  [&](Actor& v) noexcept { CHECK(v.GetEntityGuid() == aGuid); }));
    }

    CHECK(world.FindActorByEntityId(aGuid) == a.Value());
    REQUIRE(world.Shutdown());
}

// Entity 참조(Docs/Design/WorldEditing.ko.md 2.5절): Actor·Component 왕복, 파괴 요청 뒤 null,
// Level· World 밖 객체 거부, 같은 레벨을 인스턴스 둘로 편입했을 때 그 Level 기준 참조(원래 값)가 각
// 인스턴스 안으로 풀리고, 다른 Level 기준 참조(Entity ID)는 그 인스턴스의 Actor로 풀린다.
TEST(EntityRef_MakeAndResolveFollowLevelScope) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Refs");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto holder = world.SpawnActor<Actor>(params);
    REQUIRE(holder);
    auto scene = world.AddComponent<SceneComponent>(holder.Value());
    REQUIRE(scene);

    // 단독 Level: Actor는 빈 경로, Component는 이름 경로.
    auto actorRef = world.MakeEntityRef(fixture.allocator, holder.Value());
    auto sceneRef = world.MakeEntityRef(fixture.allocator, scene.Value());
    REQUIRE(actorRef && sceneRef);
    CHECK(actorRef.Value().subPath.IsEmpty());
    CHECK(!sceneRef.Value().subPath.IsEmpty());
    CHECK(world.Resolve(actorRef.Value()) == holder.Value());
    CHECK(world.Resolve(sceneRef.Value()) == scene.Value());
    auto levelRef = world.MakeEntityRef(fixture.allocator, source.Value());
    CHECK(!levelRef && levelRef.Error() == ErrorCode::InvalidArgument);

    // 같은 Level을 인스턴스 둘로 편입한다.
    const Guid instances[2] = {fixture.Instance(), fixture.Instance()};
    ObjectHandle levels[2];
    ObjectHandle placedScenes[2];
    for (usize copy = 0; copy < 2; ++copy) {
        auto reloaded = fixture.SaveAndReload(source.Value());
        REQUIRE(reloaded);
        levels[copy] = reloaded.Value().Handle();
        auto adopted = world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(instances[copy]));
        REQUIRE(adopted);
        auto actor = world.With<Level>(levels[copy],
                                       [](Level& level) noexcept { return level.Actors()[0]; });
        REQUIRE(actor);
        ObjectHandle components[1];
        auto count = world.GetComponents(actor.Value(), Span<ObjectHandle>(components, 1));
        REQUIRE(count && count.Value() == 1);
        placedScenes[copy] = components[0];
    }

    // 인스턴스 0의 Level 기준 참조는 원래 값이고, 같은 값이 각 인스턴스 Level 기준으로 그 안의
    // Component로 풀린다. Level 문맥 없이 풀면 원래 값과 같은 Entity ID인 단독 원본이다.
    auto local = world.MakeEntityRef(fixture.allocator, placedScenes[0], levels[0]);
    REQUIRE(local);
    CHECK(local.Value().entity == world.GetEntityId(holder.Value()));
    CHECK(world.Resolve(local.Value(), levels[0]) == placedScenes[0]);
    CHECK(world.Resolve(local.Value(), levels[1]) == placedScenes[1]);
    CHECK(world.Resolve(local.Value()) == scene.Value());

    // 다른 Level(원본) 기준 참조는 인스턴스 1의 Entity ID다.
    auto foreign = world.MakeEntityRef(fixture.allocator, placedScenes[1], source.Value());
    REQUIRE(foreign);
    CHECK(world.Resolve(foreign.Value(), source.Value()) == placedScenes[1]);
    CHECK(world.Resolve(foreign.Value()) == placedScenes[1]);

    // SoftEntityId 값 왕복.
    SoftEntityId stored(fixture.allocator);
    REQUIRE(stored.Assign(foreign.Value()));
    auto back = stored.ToRef(fixture.allocator);
    REQUIRE(back);
    CHECK(world.Resolve(back.Value()) == placedScenes[1]);

    // 파괴를 요청한 Component는 정리한 뒤에도(GC가 거두기 전) 풀리지 않고, Actor는 풀린다.
    REQUIRE(world.DestroyComponent(scene.Value()));
    CHECK(world.Resolve(sceneRef.Value()).IsNull());
    REQUIRE(world.Settle());
    CHECK(world.Resolve(sceneRef.Value()).IsNull());
    CHECK(world.Resolve(actorRef.Value()) == holder.Value());

    // 파괴 요청 뒤에는 풀리지 않는다.
    REQUIRE(world.DestroyActor(holder.Value()));
    CHECK(world.Resolve(actorRef.Value()).IsNull());
    CHECK(world.Resolve(sceneRef.Value()).IsNull());
    REQUIRE(world.Shutdown());
}

// 무효 relativeTransform 경고 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class InvalidTransformCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        constexpr StringView needle("invalid relative transform");
        const StringView text = event.message;
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        for (usize start = 0; start + needle.ByteCount() <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle.Data(), needle.ByteCount()) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// World 필드 편집 경로(Docs/Design/WorldEditing.ko.md 3장 WE3a): relativeTransform의 멤버 경로
// 편집이 setter를 지나고 전파는 미뤘다가 FlushDeferredEditEffects가 끝낸다, 비유한 값은 받고 경고
// (UE와 같다 — WE-D8), 실행 중 API는 거부, undo가 되돌리고 같은 전파를 미룬다, 게임 World에서
// 시작한 Static Component는 편집 경로가 거부한다.
TEST(WorldEdit_RelativeTransformGoesThroughSetterAndDefersPropagation) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    InvalidTransformCounter warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    AdoptionFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto scene = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(scene);
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(scene.Value());
    }));

    auto lease = fixture.types.Acquire(ObjectTypeIdOf<SceneComponent>());
    REQUIRE(lease);
    PropertyPathBuffer x;
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("relativeTransform.translation.x"), x));
    const ObjectHandle objects[] = {scene.Value()};
    auto worldX = [&]() noexcept {
        auto read = world.With<SceneComponent>(scene.Value(), [](SceneComponent& value) noexcept {
            auto transform = value.TryWorldTransform();
            return transform ? transform.Value().translation.x : -1.0;
        });
        return read ? read.Value() : -1.0;
    };

    // undo 기록을 먼저 남긴다(편집 전 값).
    DetachedValue before(world.Objects().ObjectAllocator());
    const Guid field = [&]() noexcept {
        for (const FieldSchema& candidate : lease.Value().Schema().fields) {
            const Span<const char> tool = EffectiveToolName(candidate);
            if (StringView(tool.Data(), tool.Size()) == StringView("relativeTransform")) {
                return candidate.id;
            }
        }
        return Guid{};
    }();
    REQUIRE(!(field == Guid{}));
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), scene.Value(), field, before));

    FieldValue moved(fixture.allocator);
    moved.kind = ValueKind::Float64;
    moved.float64 = 250.0;
    auto edited = EditField(world.Objects(), world.Access(), objects, x.View(), moved,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(world.DeferredEditEffectCount() == 1);
    world.FlushDeferredEditEffects();
    CHECK(world.DeferredEditEffectCount() == 0);
    CHECK(worldX() == 250.0);

    // 실행 중 API는 비유한 값을 거부한다(값·대기열 그대로, 경고 없음).
    Transform infinite = Transform::Identity();
    infinite.translation.x = HUGE_VAL;
    auto runtime = world.With<SceneComponent>(scene.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(infinite);
    });
    CHECK(!runtime && runtime.Error() == ErrorCode::InvalidArgument);
    CHECK(world.DeferredEditEffectCount() == 0);
    (void)logs.Pump();
    CHECK(warnings.count == 0);

    // 편집 경로는 비유한 값을 받고 Apply가 경고를 남긴다(UE와 같다 — WE-D8).
    FieldValue invalid(fixture.allocator);
    invalid.kind = ValueKind::Float64;
    invalid.float64 = HUGE_VAL;
    auto accepted = EditField(world.Objects(), world.Access(), objects, x.View(), invalid,
                              EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(accepted);
    CHECK(accepted.Value().written == 1);
    world.FlushDeferredEditEffects();
    auto relativeX = world.With<SceneComponent>(scene.Value(), [](SceneComponent& value) noexcept {
        return value.RelativeTransform().translation.x;
    });
    CHECK(relativeX && relativeX.Value() == HUGE_VAL);
    (void)logs.Pump();
    CHECK(warnings.count == 1);

    // undo는 상자를 되쓰고 Apply가 전파를 미룬다.
    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {scene.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    auto undone = ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets, 1));
    REQUIRE(undone);
    CHECK(undone.Value().written == 1);
    world.FlushDeferredEditEffects();
    CHECK(worldX() == 0.0);

    // 게임 World에서 시작한 Static Component의 변환 편집은 BeforeEdit가 거부한다.
    REQUIRE(world.With<SceneComponent>(scene.Value(), [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    auto blocked = EditField(world.Objects(), world.Access(), objects, x.View(), moved,
                             EditChangeKind::Committed, EditOrigin::User);
    CHECK(!blocked);
    CHECK(worldX() == 0.0);
    REQUIRE(world.Shutdown());
}

// LightRevision(Docs/Design/Ignis 14.9.10절)은 광원이 새로 들어올 때 오른다: 광원 더하기마다,
// 편입은 광원이 몇 개든 한 번. 광원이 아닌 컴포넌트·값 쓰기·파괴에서는 그대로다.
TEST(World_LightRevision) {
    AdoptionFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Lights");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(actor);
    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    const uint64 start = world.LightRevision();
    auto first = world.AddComponent<PointLightComponent>(actor.Value());
    REQUIRE(first);
    CHECK(world.LightRevision() == start + 1);
    auto second = world.AddComponent<PointLightComponent>(actor.Value());
    REQUIRE(second);
    CHECK(world.LightRevision() == start + 2);
    // 광원 Actor의 선언 subobject도 오른다.
    REQUIRE(world.SpawnActor<PointLight>(params));
    CHECK(world.LightRevision() == start + 3);

    auto reloaded = fixture.SaveAndReload(level.Value());
    REQUIRE(reloaded);
    REQUIRE(world.AdoptLevel(Move(reloaded.Value()), InstanceOptions(fixture.Instance())));
    CHECK(world.LightRevision() == start + 4);

    REQUIRE(world.With<PointLightComponent>(first.Value(), [](PointLightComponent& light) noexcept {
        return light.SetIntensity(3.0f);
    }));
    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    REQUIRE(world.DestroyComponent(second.Value()));
    CHECK(world.LightRevision() == start + 4);
    REQUIRE(world.Shutdown());
}

} // namespace world_level_adoption_tests_file
