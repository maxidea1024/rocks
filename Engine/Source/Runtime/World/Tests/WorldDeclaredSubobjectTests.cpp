#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/String.h>
#include <Object/ObjectOrigin.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 선언 subobject 시험이다(Docs/Design/Prefab 10.7절 — PF1d). SpawnActor가 Actor와 선언
// subobject를 한 트랜잭션에서 만들고(Outer = Actor, 이름 = 필드 도구 이름) 장부·부착 실행 상태를
// 만드는지(실패하면 모두 되돌리는지, Static 부착 규칙, Spawn Transform), AddComponent 이름 규칙
// (`<타입 도구 이름>_<n>`, Actor·타입별 다음 번호, 자르기), World가 subobject를 파괴하면(우회 파괴
// 포함) 소유 필드를 비우는지, Level 저장·편입 왕복을 본다.

using namespace rocks;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectSceneComponent;

namespace {

// 레벨 인스턴스 편입 옵션이다(LevelPackage 6.6절 LevelAdoptOptions).
LevelAdoptOptions InstanceOptions(Guid instance) noexcept {
    LevelAdoptOptions options;
    options.levelInstanceGuid = instance;
    return options;
}

// 원본 Level이 살아 있는 World에 저장본을 다시 편입하므로 레벨 인스턴스로 편입한다(Entity ID가
// 겹치지 않게 — Docs/Design/WorldEditing.ko.md 2.3절).
constexpr Guid ReloadInstance{0x5B0B1EC700000000ull, 1};

// 리플렉션 World 시험 환경이다(WorldReflectionTests와 같은 수명 순서).
struct SubobjectWorld {
    explicit SubobjectWorld(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "Subobjects";
        desc.context = {0x5753424full, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SubobjectWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() const noexcept {
        return registered && world.Get() != nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// Marking 중이면 취소하고 회수할 것이 없어질 때까지 모은다(파괴 요청한 객체의 이름이 풀린다).
bool CollectAll(World& world) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    if (objects.CollectionPhase() == GcPhase::Marking && !objects.CancelCollection(access)) {
        return false;
    }

    for (uint32 attempt = 0; attempt < 64 && objects.CollectionPhase() != GcPhase::Idle;
         ++attempt) {
        if (!objects.StepCollection(access, GcBudget{1u << 20, 0})) {
            return false;
        }
    }

    for (uint32 attempt = 0; attempt < 8; ++attempt) {
        auto collected = objects.Collect(access);
        if (!collected) {
            return false;
        }

        if (collected.Value().reclaimed == 0) {
            return true;
        }
    }

    return false;
}

// 객체 이름이 expected인지다.
bool HasName(World& world, ObjectHandle object, const char* expected) noexcept {
    SystemAllocator allocator;
    String name(allocator);
    if (!world.Objects().GetName(world.Access(), object, name)) {
        return false;
    }

    return name.View() == StringView(expected);
}

struct DeclaredParts {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredParts PartsOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredParts{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredParts{};
}

} // namespace

// SpawnActor 한 번이 Actor와 선언 subobject 셋을 만들고 배선한다: 소유 필드·components 목록(표
// 순서)·root·부착(part는 root의 자식), 기본값 덮기, 생성 출처, World 장부(등록·초기화까지 진행).
TEST(DefaultSubobject_SpawnActorSingleTransaction) {
    SubobjectWorld fixture(1);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const uint64 before = world.Objects().Stats().liveObjects;
    auto actor = world.SpawnActorDeferred<SubobjectActor>();
    REQUIRE(actor);
    CHECK(world.Objects().Stats().liveObjects == before + 4);
    const DeclaredParts parts = PartsOf(world, actor.Value());
    REQUIRE(!parts.root.IsNull() && !parts.part.IsNull() && !parts.logic.IsNull());

    auto listed = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        const Span<const ObjectHandle> components = value.Components();
        return components.Size() == 3 && components[0] == parts.root &&
               components[1] == parts.part && components[2] == parts.logic &&
               value.RootComponent() == parts.root;
    });
    CHECK(listed && listed.Value());

    auto attached = world.With<SceneComponent>(
        parts.part, [&](SceneComponent& value) noexcept { return value.Parent() == parts.root; });
    CHECK(attached && attached.Value());
    auto children = world.With<SceneComponent>(parts.root, [&](SceneComponent& value) noexcept {
        return value.Children().Size() == 1 && value.Children()[0] == parts.part;
    });
    CHECK(children && children.Value());

    auto setting = world.With<SubobjectSceneComponent>(
        parts.part, [](SubobjectSceneComponent& value) noexcept { return value.setting; });
    CHECK(setting && setting.Value() == SubobjectActor::DefaultPartSetting);
    for (const ObjectHandle part : {parts.root, parts.part, parts.logic}) {
        auto origin = world.Objects().GetOrigin(world.Access(), part);
        CHECK(origin && origin.Value() == ObjectOrigin::ClassSubobject);
        auto owner =
            world.With<Component>(part, [](Component& value) noexcept { return value.GetOwner(); });
        CHECK(owner && owner.Value() == actor.Value());
    }

    REQUIRE(world.FinishSpawning(actor.Value()));
    for (const ObjectHandle part : {parts.root, parts.part, parts.logic}) {
        auto registered = world.With<Component>(
            part, [](Component& value) noexcept { return value.IsRegistered(); });
        CHECK(registered && registered.Value());
    }

    REQUIRE(world.Shutdown());
}

// 선언 subobject와 AddComponent Component의 Outer는 소유 Actor다. 선언 subobject 이름은 필드 도구
// 이름, AddComponent는 `<타입 도구 이름>_<n>`이고 생성 출처는 Default다.
TEST(DefaultSubobject_ComponentOuterIsActor) {
    SubobjectWorld fixture(2);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<SubobjectActor>();
    REQUIRE(actor);
    const DeclaredParts parts = PartsOf(world, actor.Value());
    auto added = world.AddComponent<SubobjectSceneComponent>(actor.Value());
    REQUIRE(added);

    const ObjectAccessContext access = world.Access();
    for (const ObjectHandle part : {parts.root, parts.part, parts.logic, added.Value()}) {
        auto outer = world.Objects().GetOuter(access, part);
        CHECK(outer && outer.Value() == actor.Value());
    }

    CHECK(HasName(world, parts.root, "root"));
    CHECK(HasName(world, parts.part, "part"));
    CHECK(HasName(world, parts.logic, "logic"));
    CHECK(HasName(world, added.Value(), "SubobjectSceneComponent_0"));
    auto origin = world.Objects().GetOrigin(access, added.Value());
    CHECK(origin && origin.Value() == ObjectOrigin::Default);
    REQUIRE(world.Shutdown());
}

// AddComponent 번호는 그 Actor·타입의 다음 번호에서 시작한 빈 첫 수다. 파괴 요청한 Component의
// 이름은 정리·회수 전까지 점유이고, 회수 뒤에도 번호를 되쓰지 않는다(UE처럼). Actor마다 따로 센다.
TEST(AddComponent_NamesUseTypeCounter) {
    SubobjectWorld fixture(3);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    auto other = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor && other);
    auto first = world.AddComponent<SceneComponent>(actor.Value());
    auto second = world.AddComponent<SceneComponent>(actor.Value());
    auto third = world.AddComponent<SceneComponent>(actor.Value());
    auto elsewhere = world.AddComponent<SceneComponent>(other.Value());
    auto logic = world.AddComponent<Component>(actor.Value());
    REQUIRE(first && second && third && elsewhere && logic);
    CHECK(HasName(world, first.Value(), "SceneComponent_0"));
    CHECK(HasName(world, second.Value(), "SceneComponent_1"));
    CHECK(HasName(world, third.Value(), "SceneComponent_2"));
    CHECK(HasName(world, elsewhere.Value(), "SceneComponent_0"));
    CHECK(HasName(world, logic.Value(), "Component_0"));

    // 파괴 요청만 한 Component(다음 Tick 정리 전)는 이름을 쥐고 있다.
    REQUIRE(world.DestroyComponent(second.Value()));
    auto pending = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(pending);
    CHECK(HasName(world, pending.Value(), "SceneComponent_3"));

    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(CollectAll(world));
    auto next = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(next);
    CHECK(HasName(world, next.Value(), "SceneComponent_4"));

    // 번호 표는 Actor마다다 — 파괴 뒤 새 Actor는 0부터 센다(파괴가 그 Actor 항목을 뺀다).
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(CollectAll(world));
    auto fresh = world.SpawnActorDeferred<Actor>();
    REQUIRE(fresh);
    auto again = world.AddComponent<SceneComponent>(fresh.Value());
    REQUIRE(again);
    CHECK(HasName(world, again.Value(), "SceneComponent_0"));
    REQUIRE(world.Shutdown());
}

// World가 선언 subobject를 파괴하면 소유 필드를 비운다(Root면 Actor root도) — 남은 강한 참조가 파괴
// 대기 객체를 붙잡지 않아 회수된다.
TEST(DefaultSubobject_DestroyClearsOwnerField) {
    SubobjectWorld fixture(4);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    const DeclaredParts parts = PartsOf(world, actor.Value());
    REQUIRE(world.DestroyComponent(parts.logic));
    REQUIRE(world.DestroyComponent(parts.root));
    REQUIRE(world.Tick(1.0 / 60.0));

    const DeclaredParts after = PartsOf(world, actor.Value());
    CHECK(after.root.IsNull() && after.logic.IsNull());
    CHECK(after.part == parts.part);
    auto root = world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root && root.Value().IsNull());

    REQUIRE(CollectAll(world));
    CHECK(world.Resolve<SceneComponent>(parts.root).Error() == ErrorCode::StaleHandle);
    CHECK(world.Resolve<Component>(parts.logic).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// Commit 뒤 장부 단계(타입 규칙 — 선언 subobject 둘이 unique)에서 SpawnActor가 실패하면 Actor와
// subobject를 모두 파괴 요청해 되돌린다. Level 클러스터(기본 켜짐)에 가입한 subobject도 회수된다 —
// 요청 없이 두면 루트가 산 동안 고아 소속으로 남는다. 성공한 Spawn도 DestroyActor 뒤 모두 회수된다.
TEST(DefaultSubobject_SpawnFailureRollsBackEverything) {
    SubobjectWorld fixture(5);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(CollectAll(world));
    const uint64 before = world.Objects().Stats().liveObjects;
    const WorldStats stats = world.Stats();

    auto failed = world.SpawnActorDeferred<world_fixture::SubobjectClashActor>();
    CHECK(!failed && failed.Error() == ErrorCode::AlreadyExists);
    const WorldStats after = world.Stats();
    CHECK(after.actors == stats.actors && after.components == stats.components);
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(CollectAll(world));
    CHECK(world.Objects().Stats().liveObjects == before);

    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    CHECK(world.Stats().components == stats.components + 3);
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(CollectAll(world));
    CHECK(world.Objects().Stats().liveObjects == before);
    CHECK(world.Stats().components == stats.components);
    REQUIRE(world.Shutdown());
}

// Static subobject가 Movable root에 붙도록 선언됐으면 부착을 끊는다(ERD59 — 경고 로그). Spawn은
// 성공한다.
TEST(DefaultSubobject_StaticPartDetachesFromMovableRoot) {
    SubobjectWorld fixture(6);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<world_fixture::SubobjectStaticPartActor>();
    REQUIRE(actor);
    auto parts = world.With<world_fixture::SubobjectStaticPartActor>(
        actor.Value(), [](world_fixture::SubobjectStaticPartActor& value) noexcept {
            return DeclaredParts{value.Root(), value.Part(), ObjectHandle{}};
        });
    REQUIRE(parts);
    auto detached =
        world.With<SceneComponent>(parts.Value().part, [](SceneComponent& value) noexcept {
            return value.Parent().IsNull() && value.Mobility() == ComponentMobility::Static;
        });
    CHECK(detached && detached.Value());
    auto childless = world.With<SceneComponent>(
        parts.Value().root, [](SceneComponent& value) noexcept { return value.Children().Size(); });
    CHECK(childless && childless.Value() == 0);
    REQUIRE(world.Shutdown());
}

// World API를 거치지 않은 파괴(Registry RequestDestroy — 우회 파괴)도 다음 Tick 복구가 소유 필드를
// 비운다.
TEST(DefaultSubobject_BypassedDestroyClearsOwnerField) {
    SubobjectWorld fixture(7);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    const DeclaredParts parts = PartsOf(world, actor.Value());
    REQUIRE(world.Objects().RequestDestroy(world.Access(), parts.logic));
    REQUIRE(world.Tick(1.0 / 60.0));
    const DeclaredParts after = PartsOf(world, actor.Value());
    CHECK(after.logic.IsNull());
    CHECK(after.root == parts.root && after.part == parts.part);
    REQUIRE(world.Shutdown());
}

// 선언 subobject를 가진 Actor의 Level을 저장해 다시 읽고 편입하면 graph 복원이 subobject를 만들고
// (Outer = Actor, 생성 출처 ClassSubobject, 기본값 덮기) 편입이 부착 실행 상태를 다시 만든다.
TEST(DefaultSubobject_LevelRoundTripAdoptsDeclaredSubobjects) {
    SubobjectWorld fixture(8);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Saved");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto original = world.SpawnActor<SubobjectActor>(params);
    REQUIRE(original);

    auto bytes =
        SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), source.Value());
    REQUIRE(bytes);
    // World registry에 WorldOnly 객체를 다시 읽으려면 바깥 생성 허가가 있어야
    // 한다(LevelPackage 6.7절).
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    REQUIRE(loaded);
    const ObjectHandle level = loaded.Value().Handle();
    auto adopted = world.AdoptLevel(Move(loaded.Value()), InstanceOptions(ReloadInstance));
    permit.Value().Release();
    REQUIRE(adopted);
    CHECK(adopted.Value().droppedEntries == 0);

    auto first = world.With<Level>(level, [](Level& value) noexcept {
        return value.Actors().Size() == 1 ? value.Actors()[0] : ObjectHandle{};
    });
    REQUIRE(first && !first.Value().IsNull() && first.Value() != original.Value());
    const ObjectHandle actor = first.Value();
    const DeclaredParts parts = PartsOf(world, actor);
    REQUIRE(!parts.root.IsNull() && !parts.part.IsNull() && !parts.logic.IsNull());
    for (const ObjectHandle part : {parts.root, parts.part, parts.logic}) {
        auto outer = world.Objects().GetOuter(world.Access(), part);
        CHECK(outer && outer.Value() == actor);
        auto origin = world.Objects().GetOrigin(world.Access(), part);
        CHECK(origin && origin.Value() == ObjectOrigin::ClassSubobject);
    }

    auto attached = world.With<SceneComponent>(
        parts.part, [&](SceneComponent& value) noexcept { return value.Parent() == parts.root; });
    CHECK(attached && attached.Value());
    auto setting = world.With<SubobjectSceneComponent>(
        parts.part, [](SubobjectSceneComponent& value) noexcept { return value.setting; });
    CHECK(setting && setting.Value() == SubobjectActor::DefaultPartSetting);
    auto listed = world.With<Actor>(actor, [&](Actor& value) noexcept {
        return value.Components().Size() == 3 && value.RootComponent() == parts.root;
    });
    CHECK(listed && listed.Value());
    REQUIRE(world.Shutdown());
}

// 이름이 64 byte를 넘지 않게 타입 도구 이름을 자른다(Sparks `A.B` 이름의 마지막 조각 규칙은 C++
// 타입 이름에 점이 없어 Sparks 타입이 생길 때 시험한다).
TEST(AddComponent_LongToolNameIsTruncated) {
    SubobjectWorld fixture(9);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto added = world.AddComponent<world_fixture::SubobjectLongNamedComponent>(actor.Value());
    REQUIRE(added);

    // 번호 접미 "_0"의 byte 수다.
    constexpr usize SuffixBytes = 2;
    char expected[MaxNameComponentBytes + 1] = {};
    const char* tail = world_fixture::SubobjectLongNamedComponent::LongToolName;
    usize length = 0;
    for (; length < MaxNameComponentBytes - SuffixBytes; ++length) {
        expected[length] = tail[length];
    }

    expected[length++] = '_';
    expected[length++] = '0';
    CHECK(length == MaxNameComponentBytes);
    CHECK(HasName(world, added.Value(), expected));
    REQUIRE(world.Shutdown());
}

// Spawn 인자 Transform은 선언 root에 걸린다(root가 PreAwake 전에 이미 있다 — 10.7절 hook 순서).
TEST(DefaultSubobject_SpawnTransformAppliesToDeclaredRoot) {
    SubobjectWorld fixture(10);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    SpawnParams params;
    params.hasTransform = true;
    params.transform.translation = Vec3d(100.0, 20.0, -5.0);
    auto actor = world.SpawnActor<SubobjectActor>(params);
    REQUIRE(actor);
    const DeclaredParts parts = PartsOf(world, actor.Value());
    auto placed = world.With<SceneComponent>(parts.root, [](SceneComponent& value) noexcept {
        const Vec3d at = value.RelativeTransform().translation;
        return at.x == 100.0 && at.y == 20.0 && at.z == -5.0;
    });
    CHECK(placed && placed.Value());
    REQUIRE(world.Shutdown());
}

// 엔진 Actor root(ERD37 — PF1e)는 선언 subobject로 저장·복원된다: 광원 root가 생성 출처
// ClassSubobject·Outer = Actor로 다시 생기고 기본값(Stationary)과 광원 접근자가 이어진다.
TEST(DefaultSubobject_EngineActorRootSavedAsSubobject) {
    SubobjectWorld fixture(11);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto source = world.CreateLevel("Lights");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto original = world.SpawnActor<PointLight>(params);
    REQUIRE(original);

    auto bytes =
        SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), source.Value());
    REQUIRE(bytes);
    // World registry에 WorldOnly 객체를 다시 읽으려면 바깥 생성 허가가 있어야
    // 한다(LevelPackage 6.7절).
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    REQUIRE(loaded);
    const ObjectHandle level = loaded.Value().Handle();
    auto adopted = world.AdoptLevel(Move(loaded.Value()), InstanceOptions(ReloadInstance));
    permit.Value().Release();
    REQUIRE(adopted);
    CHECK(adopted.Value().failedActors == 0);

    auto first = world.With<Level>(level, [](Level& value) noexcept {
        return value.Actors().Size() == 1 ? value.Actors()[0] : ObjectHandle{};
    });
    REQUIRE(first && !first.Value().IsNull());
    const ObjectHandle actor = first.Value();
    auto light = world.With<PointLight>(actor, [](PointLight& value) noexcept {
        return value.LightComponentHandle() == value.RootComponent() ? value.RootComponent()
                                                                     : ObjectHandle{};
    });
    REQUIRE(light && !light.Value().IsNull());
    auto outer = world.Objects().GetOuter(world.Access(), light.Value());
    CHECK(outer && outer.Value() == actor);
    auto origin = world.Objects().GetOrigin(world.Access(), light.Value());
    CHECK(origin && origin.Value() == ObjectOrigin::ClassSubobject);
    CHECK(HasName(world, light.Value(), "pointLightComponent"));
    auto mobility = world.With<PointLightComponent>(
        light.Value(), [](PointLightComponent& value) noexcept { return value.Mobility(); });
    CHECK(mobility && mobility.Value() == ComponentMobility::Stationary);
    auto listed =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Components().Size(); });
    CHECK(listed && listed.Value() == 1);
    REQUIRE(world.Shutdown());
}
