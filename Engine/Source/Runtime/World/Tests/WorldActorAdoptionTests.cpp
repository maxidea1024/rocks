#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/LevelMembership.h>
#include <World/WorldCreationPermit.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <stdio.h>
#include <string.h>

// Actor 묶음 편입 시험이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2절 — PF3a): spawn 목록·위치·
// 떼기, 구간 원자 hook, hook 안 편입, 변경 없는 거부, 구움·바깥 부착, Level 클러스터, 외부 장부
// 칸, DestroyLevel, Placed 목록.
using namespace rocks;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedPartActor;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectClashActor;
namespace world_actor_adoption_tests_file {

namespace {

constexpr uint32 MaxEvents = 64;
char events[MaxEvents + 1] = {};
uint32 eventCount = 0;

void Note(char value) noexcept {
    if (eventCount < MaxEvents) {
        events[eventCount++] = value;
        events[eventCount] = '\0';
    }
}

void ResetEvents() noexcept {
    eventCount = 0;
    events[0] = '\0';
}

bool EventsAre(const char* expected) noexcept {
    const bool same = strcmp(events, expected) == 0;
    if (!same) {
        printf("  events = \"%s\", expected \"%s\"\n", events, expected);
    }

    return same;
}

// hook 순서를 남기는 Actor다: 깨우기 a·켜기 e·파괴 d, fail이면 OnAwake가 실패한다(f).
class HookActor final : public Actor {
    ROCKS_NATIVE_TYPE(HookActor, Actor, 0x6a1d3e7c90b24f58ull, 0xb27c4e19d05a3f86ull)

public:
    explicit HookActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override;

    void OnEnable() noexcept override {
        Note('e');
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Note('d');
    }

    bool fail = false;
    // 마지막으로 깬 HookActor가 OnAwake에서 본 권한이다.
    static inline bool awakeAuthority = false;
};

// 다음으로 깨는 HookActor가 OnAwake 안에서 부를 편입이다(hook 안 편입 시험).
using NestedAdopt = void (*)(World& world) noexcept;
NestedAdopt nestedAdopt = nullptr;

Result<void> HookActor::OnAwake() noexcept {
    if (fail) {
        Note('f');
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Note('a');
    awakeAuthority = HasAuthority();
    if (nestedAdopt != nullptr) {
        const NestedAdopt run = nestedAdopt;
        nestedAdopt = nullptr;
        run(GetWorld());
    }

    return Result<void>::Success();
}

// 외부 장부 통지 기록이다.
struct LedgerLog {
    ObjectHandle actors[16];
    uint32 entries[16] = {};
    uint32 instances[16] = {};
    uint32 count = 0;
};

void OnLedgerRelease(ObjectHandle actor, uint32 entry, uint32 instance, void* user) noexcept {
    auto* log = static_cast<LedgerLog*>(user);
    if (log->count < 16) {
        log->actors[log->count] = actor;
        log->entries[log->count] = entry;
        log->instances[log->count] = instance;
        ++log->count;
    }
}

constexpr uint32 MaxBatch = 4;
// 장부 밖 정리 뒤 전체 수집이 회수를 마칠 때까지 돌리는 프레임 수다(기본 예산으로 몇 개 객체).
constexpr uint32 DiscardReclaimFrames = 8;
constexpr uint32 MaxBatchNodes = 64;
// 앵커 월드 행렬 비교 허용 오차다.
constexpr double MatrixTolerance = 1.0e-9;

struct AdoptWorld {
    explicit AdoptWorld(uint64 context, WorldKind kind = WorldKind::Game,
                        Span<const WorldSubsystemType> subsystems = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<HookActor>(types);
        registered = registered && token;
        if (token) {
            hookToken = token.Value();
            hookRegistered = true;
        }

        WorldDesc desc;
        desc.name = "Adopt";
        desc.context = {0x41444f50ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = subsystems;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AdoptWorld() {
        world.Reset();
        if (hookRegistered) {
            CHECK(types.Unregister(hookToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    // type Actor count개(선언 subobject 포함)를 바깥 생성 허가로 만들어 Commit한다. cluster면
    // Commit 전에 level 클러스터에 가입시킨다.
    bool Build(TypeId type, usize count, RootRef<Object>* out, ObjectHandle level = {},
               bool cluster = false) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit || count > MaxBatch) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        ObjectHandle roots[MaxBatch];
        ObjectHandle nodes[MaxBatchNodes];
        usize nodeCount = 0;
        for (usize index = 0; index < count; ++index) {
            auto actor = context.Value()->Create<Actor>(type);
            if (!actor) {
                return false;
            }

            roots[index] = actor.Value();
            nodes[nodeCount++] = actor.Value();
            ObjectHandle subobjects[MaxClassSubobjects];
            auto made = context.Value()->CreateDeclaredSubobjects(
                actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects));
            if (!made) {
                return false;
            }

            for (usize sub = 0; sub < made.Value(); ++sub) {
                nodes[nodeCount++] = subobjects[sub];
            }
        }

        if (cluster) {
            if (!world->PrepareActorCluster(*context.Value(), level,
                                            Span<const ObjectHandle>(nodes, nodeCount))) {
                return false;
            }
        }

        return context.Value()
            ->Commit(Span<const ObjectHandle>(roots, count), Span<RootRef<Object>>(out, count))
            .IsOk();
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool Frame() noexcept {
        return world->Tick(1.0 / 60.0).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken hookToken{};
    bool hookRegistered = false;
    bool registered = false;
    UniquePtr<World> world;
};

ActorAdoptGroup Group(uint32 count) noexcept {
    ActorAdoptGroup group;
    group.actorCount = count;
    return group;
}

ActorAdoptOptions Options(Span<const Guid> ids, Span<const ActorAdoptGroup> groups) noexcept {
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = groups;
    return options;
}

// Subsystem Initialize 안 장부 묶기 기록이다(그 안에서 spawn한 HookActor의 OnAwake — 더 깊은 hook —
// 의 결과와 Initialize 자체의 결과).
struct LedgerInitRecord {
    ErrorCode nested = ErrorCode::None;
    ErrorCode direct = ErrorCode::None;
    LedgerLog log;
};

LedgerInitRecord ledgerInit;

void BindFromHook(World& world) noexcept {
    auto bound = world.BindActorLedger(&OnLedgerRelease, &ledgerInit.log);
    ledgerInit.nested = bound ? ErrorCode::None : bound.Error();
}

// Initialize에서 장부를 묶는 Subsystem이다(Prefab PrefabSubsystem의 자리 — 12.2.3절).
class LedgerOwnerSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        nestedAdopt = &BindFromHook;
        auto spawned = world.SpawnActor<HookActor>();
        nestedAdopt = nullptr;
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        auto bound = world.BindActorLedger(&OnLedgerRelease, &ledgerInit.log);
        ledgerInit.direct = bound ? ErrorCode::None : bound.Error();
        return Result<void>::Success();
    }

    void Deinitialize(World& world) noexcept override {
        world.UnbindActorLedger();
    }
};

} // namespace

// 실행 중 생성 목록: 영속 actors가 아니라 spawnedActors 끝에 붙고 Level 소속·Entity ID·위치가
// 맞는다. 게임 World의 파괴는 끝 원소와 바꿔 뗀다(남은 Actor의 위치를 고친다).
TEST(World_AdoptActorsIntoSpawnedList) {
    AdoptWorld env(1);
    REQUIRE(env.Ready());
    World& world = *env.world;
    RootRef<Object> held[3];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 3, held));
    const ObjectHandle a = held[0].Handle();
    const ObjectHandle b = held[1].Handle();
    const ObjectHandle c = held[2].Handle();
    const Guid ids[] = {Guid{0xA1, 1}, Guid{0xA1, 2}, Guid{0xA1, 3}};
    const ActorAdoptGroup groups[] = {Group(3)};
    auto adopted = world.AdoptActors(held, Options(ids, groups));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 3);
    CHECK(adopted.Value().failedGroups == 0);
    for (const RootRef<Object>& root : held) {
        CHECK(root.Handle().IsNull());
    }

    const ObjectHandle level = world.PersistentLevel();
    // 영속 목록에는 persistent Level의 WorldSettings만 있다.
    auto lists = world.With<Level>(level, [&](Level& value) noexcept {
        return value.Actors().Size() == 1 && value.SpawnedActors().Size() == 3 &&
               value.SpawnedActors()[0] == a && value.SpawnedActors()[2] == c;
    });
    REQUIRE(lists);
    CHECK(lists.Value());
    CHECK(world.GetActorLevel(b).Value() == level);
    CHECK(world.FindActorByEntityId(ids[1]) == b);
    CHECK(world.GetActorState(a).Value() == ActorState::Initialized);
    // 저장 값 entityGuid도 World 안 Entity ID다(SpawnActor의 불변식 — MakeEntityRef가 같은
    // Level에서 저장 값을 쓴다).
    auto stored = world.With<Actor>(a, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(stored);
    CHECK(stored.Value() == ids[0]);
    auto ref = world.MakeEntityRef(env.allocator, b, level);
    REQUIRE(ref);
    CHECK(world.Resolve(ref.Value(), level) == b);

    REQUIRE(world.DestroyActor(a));
    REQUIRE(env.Frame());
    auto swapped = world.With<Level>(level, [&](Level& value) noexcept {
        return value.SpawnedActors().Size() == 2 && value.SpawnedActors()[0] == c &&
               value.SpawnedActors()[1] == b;
    });
    REQUIRE(swapped);
    CHECK(swapped.Value());
    REQUIRE(world.DestroyActor(c));
    REQUIRE(world.DestroyActor(b));
    REQUIRE(env.Frame());
    CHECK(world.FindActorByEntityId(ids[1]).IsNull());
    REQUIRE(world.Shutdown());
}

// 구간 원자 hook: 한 구간의 OnAwake가 실패하면 그 구간의 나머지가 모두 파괴되고(깨운 Actor는
// OnDestroy), 켜기(OnEnable)는 없다. 다른 구간은 깨운 뒤 켠다. 구간 실패는 오류가 아니다.
TEST(World_AdoptActorsGroupAwakeFailureDestroysGroup) {
    AdoptWorld env(2);
    REQUIRE(env.Ready());
    World& world = *env.world;
    RootRef<Object> held[3];
    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 3, held));
    const ObjectHandle first = held[0].Handle();
    const ObjectHandle failing = held[1].Handle();
    const ObjectHandle other = held[2].Handle();
    REQUIRE(world.With<HookActor>(failing, [](HookActor& value) noexcept { value.fail = true; }));
    const Guid ids[] = {Guid{0xB1, 1}, Guid{0xB1, 2}, Guid{0xB1, 3}};
    const ActorAdoptGroup groups[] = {Group(2), Group(1)};
    uint8 failed[2] = {9, 9};
    ResetEvents();
    auto adopted = world.AdoptActors(held, Options(ids, groups), Span<uint8>(failed, 2));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 3);
    CHECK(adopted.Value().failedGroups == 1);
    CHECK(failed[0] == 1 && failed[1] == 0);
    // 첫 구간: 깨우기 a, 실패 f(그 Actor는 OnDestroy 없이 정리). 둘째 구간: 깨우기 a, 켜기 e.
    CHECK(EventsAre("afae"));
    CHECK(world.GetActorState(first).Value() == ActorState::PendingDestroy);
    CHECK(world.GetActorState(other).Value() == ActorState::Initialized);
    REQUIRE(env.Frame());
    // 깨운 첫 Actor는 정리에서 OnDestroy를 받는다.
    CHECK(EventsAre("afaed"));
    CHECK(!world.GetActorState(first));
    CHECK(!world.GetActorState(failing));
    REQUIRE(world.Shutdown());
}

// hook 안 편입: OnAwake 안에서 다른 묶음을 편입할 수 있다(SpawnActor와 같다).
TEST(World_AdoptActorsInsideHook) {
    AdoptWorld env(3);
    REQUIRE(env.Ready());
    World& world = *env.world;
    static AdoptWorld* active = nullptr;
    static bool nestedOk = false;
    active = &env;
    nestedOk = false;
    nestedAdopt = [](World& inside) noexcept {
        RootRef<Object> inner[1];
        if (!active->Build(ObjectTypeIdOf<SubobjectActor>(), 1, inner)) {
            return;
        }

        const Guid id[] = {Guid{0xC1, 9}};
        const ActorAdoptGroup group[] = {Group(1)};
        nestedOk = inside.AdoptActors(inner, Options(id, group)).IsOk();
    };
    RootRef<Object> held[1];
    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 1, held));
    const Guid ids[] = {Guid{0xC1, 1}};
    const ActorAdoptGroup groups[] = {Group(1)};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));
    CHECK(nestedOk);
    CHECK(!world.FindActorByEntityId(Guid{0xC1, 9}).IsNull());
    nestedAdopt = nullptr;
    active = nullptr;
    REQUIRE(world.Shutdown());
}

// 변경 없는 거부: 잘못된 인자·Entity ID·장부·owner·부착 부모·구움·Placed는 아무것도 바꾸지 않고
// 받은 Actor를 모두 파괴 요청한다(장부 밖이라 World에 남지 않는다).
TEST(World_AdoptActorsRejectsWithoutChange) {
    AdoptWorld env(4);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto existing = world.SpawnActor<SubobjectActor>();
    REQUIRE(existing);
    const Guid taken = world.GetEntityId(existing.Value());
    const ObjectHandle existingRoot = env.RootOf(existing.Value());
    REQUIRE(!existingRoot.IsNull());

    auto attempt = [&](ErrorCode expected, auto&& shape) noexcept {
        RootRef<Object> held[1];
        if (!env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held)) {
            return false;
        }

        const ObjectHandle actor = held[0].Handle();
        Guid ids[] = {Guid{0xD1, 1}};
        ActorAdoptGroup groups[] = {Group(1)};
        ActorAdoptOptions options = Options(ids, groups);
        shape(ids[0], groups[0], options);
        auto adopted = world.AdoptActors(held, options);
        const bool rejected = !adopted && adopted.Error() == expected;
        if (!rejected) {
            printf("  adopt result %s\n", adopted ? "Success" : ErrorCodeName(adopted.Error()));
        }

        // 장부에 없고 받은 root는 놓였다.
        return rejected && held[0].Handle().IsNull() && !world.GetActorState(actor);
    };

    CHECK(attempt(ErrorCode::InvalidArgument,
                  [](Guid& id, ActorAdoptGroup&, ActorAdoptOptions&) { id = Guid{}; }));
    CHECK(attempt(ErrorCode::AlreadyExists,
                  [&](Guid& id, ActorAdoptGroup&, ActorAdoptOptions&) { id = taken; }));
    CHECK(attempt(ErrorCode::InvalidArgument, [](Guid&, ActorAdoptGroup& group,
                                                 ActorAdoptOptions&) { group.ledgerEntry = 3; }));
    // 둘째 칸만 있는 구간(첫 칸 0)은 InvalidArgument다(Docs/Design/Prefab 14.5절).
    CHECK(
        attempt(ErrorCode::InvalidArgument, [](Guid&, ActorAdoptGroup& group, ActorAdoptOptions&) {
            group.ledgerInstance = 3;
        }));
    CHECK(attempt(ErrorCode::StaleHandle, [&](Guid&, ActorAdoptGroup& group, ActorAdoptOptions&) {
        group.owner = existingRoot;
    }));
    CHECK(attempt(ErrorCode::StaleHandle, [&](Guid&, ActorAdoptGroup& group, ActorAdoptOptions&) {
        group.attachParent = existing.Value();
    }));
    CHECK(attempt(ErrorCode::InvalidArgument,
                  [](Guid&, ActorAdoptGroup& group, ActorAdoptOptions&) { group.actorCount = 2; }));
    CHECK(attempt(ErrorCode::Unsupported, [](Guid&, ActorAdoptGroup&, ActorAdoptOptions& options) {
        options.list = ActorAdoptList::Placed;
    }));
    // 구움 shear: 회전한 root를 비균일 scale로 굽는다(Transform.h 47-49행).
    {
        RootRef<Object> held[1];
        REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held));
        const ObjectHandle actor = held[0].Handle();
        const ObjectHandle root = env.RootOf(actor);
        REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
            Transform tilted;
            tilted.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value();
            return value.SetRelativeTransform(tilted);
        }));
        const Guid ids[] = {Guid{0xD2, 1}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = ActorAdoptTransform::Bake;
        group.transform.scale = Vec3d(1.0, 3.0, 1.0);
        const ActorAdoptGroup groups[] = {group};
        auto adopted = world.AdoptActors(held, Options(ids, groups));
        CHECK(!adopted && adopted.Error() == ErrorCode::Unsupported);
        CHECK(!world.GetActorState(actor));
    }

    // 타입 규칙(Actor마다 한 번 보는 묶음 검사): 선언 subobject 둘이 unique 규칙에 걸린다.
    {
        RootRef<Object> held[1];
        REQUIRE(env.Build(ObjectTypeIdOf<SubobjectClashActor>(), 1, held));
        const ObjectHandle actor = held[0].Handle();
        const Guid ids[] = {Guid{0xD3, 1}};
        const ActorAdoptGroup groups[] = {Group(1)};
        auto adopted = world.AdoptActors(held, Options(ids, groups));
        CHECK(!adopted && adopted.Error() == ErrorCode::AlreadyExists);
        CHECK(!world.GetActorState(actor));
    }

    auto lists = world.With<Level>(world.PersistentLevel(), [](Level& value) noexcept {
        return value.SpawnedActors().Size();
    });
    REQUIRE(lists);
    CHECK(lists.Value() == 0);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
}

// 구움·바깥 부착: 최상위 root의 상대 Transform = 원형 상대 × 구간 Transform이고, attachParent가
// 있으면 그 SceneComponent에 붙는다(부착 실행 상태·attachParent 필드). owner·instigator는 구간의
// 모든 Actor에 쓴다.
TEST(World_AdoptActorsBakesTransformAndAttaches) {
    AdoptWorld env(5);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto anchor = world.SpawnActor<SubobjectActor>();
    REQUIRE(anchor);
    const ObjectHandle anchorRoot = env.RootOf(anchor.Value());
    RootRef<Object> held[2];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 2, held));
    const ObjectHandle placed = held[0].Handle();
    const ObjectHandle attached = held[1].Handle();
    const Guid ids[] = {Guid{0xE1, 1}, Guid{0xE1, 2}};
    ActorAdoptGroup first = Group(1);
    first.transformMode = ActorAdoptTransform::Bake;
    first.transform.translation = Vec3d(100.0, -20.0, 5.0);
    first.owner = anchor.Value();
    ActorAdoptGroup second = Group(1);
    second.transformMode = ActorAdoptTransform::Bake;
    second.transform.translation = Vec3d(0.0, 0.0, 30.0);
    second.attachParent = anchorRoot;
    second.instigator = anchor.Value();
    const ActorAdoptGroup groups[] = {first, second};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));

    auto baked = world.With<SceneComponent>(env.RootOf(placed), [](SceneComponent& value) noexcept {
        return value.RelativeTransform().translation == Vec3d(100.0, -20.0, 5.0) &&
               value.Parent().IsNull();
    });
    REQUIRE(baked);
    CHECK(baked.Value());
    auto linked =
        world.With<SceneComponent>(env.RootOf(attached), [&](SceneComponent& value) noexcept {
            return value.RelativeTransform().translation == Vec3d(0.0, 0.0, 30.0) &&
                   value.Parent() == anchorRoot;
        });
    REQUIRE(linked);
    CHECK(linked.Value());
    auto owners = world.With<Actor>(placed, [](Actor& value) noexcept { return value.Owner(); });
    CHECK(owners && owners.Value() == anchor.Value());
    auto instigators =
        world.With<Actor>(attached, [](Actor& value) noexcept { return value.Instigator(); });
    CHECK(instigators && instigators.Value() == anchor.Value());
    REQUIRE(world.Shutdown());
}

// 앵커 편입(Docs/Design/Prefab 14.6절): 최상위 root relative는 그대로이고 앵커 = 구간
// transform이다. 회전한 root를 비균일 scale로 놓아도(구움은 shear Unsupported) 월드 행렬 = 상대 ×
// 앵커 행렬이다. attachParent가 있으면 앵커는 그 부모 frame 앞이다. Actor를 파괴하면 앵커 항목도
// 사라진다.
TEST(World_AdoptActorsAnchorsTopRoots) {
    AdoptWorld env(9);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto parentActor = world.SpawnActor<SubobjectActor>();
    REQUIRE(parentActor);
    const ObjectHandle parentRoot = env.RootOf(parentActor.Value());
    REQUIRE(world.With<SceneComponent>(parentRoot, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, 30.0));
    }));
    RootRef<Object> held[2];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 2, held));
    const ObjectHandle tilted = held[0].Handle();
    const ObjectHandle attached = held[1].Handle();
    Transform tilt;
    tilt.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value();
    tilt.translation = Vec3d(10.0, 0.0, 0.0);
    REQUIRE(world.With<SceneComponent>(env.RootOf(tilted), [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(tilt);
    }));
    const Guid ids[] = {Guid{0xE3, 1}, Guid{0xE3, 2}};
    ActorAdoptGroup first = Group(1);
    first.transformMode = ActorAdoptTransform::Anchor;
    first.transform.translation = Vec3d(100.0, 0.0, 0.0);
    first.transform.scale = Vec3d(1.0, 3.0, 1.0);
    ActorAdoptGroup second = Group(1);
    second.transformMode = ActorAdoptTransform::Anchor;
    second.transform.translation = Vec3d(0.0, 5.0, 0.0);
    second.attachParent = parentRoot;
    const ActorAdoptGroup groups[] = {first, second};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));

    const ObjectHandle tiltedRoot = env.RootOf(tilted);
    auto anchor = world.GetComponentAnchor(tiltedRoot);
    REQUIRE(anchor);
    CHECK(anchor.Value().scale == first.transform.scale);
    CHECK(anchor.Value().translation == first.transform.translation);
    auto exact = world.With<SceneComponent>(tiltedRoot, [&](SceneComponent& value) noexcept {
        const Mat4d expected = tilt.ToMatrix() * first.transform.ToMatrix();
        const Mat4d actual = value.WorldMatrix();
        bool same = value.RelativeTransform().translation == tilt.translation &&
                    value.RelativeTransform().rotation == tilt.rotation;
        for (usize index = 0; index < 16; ++index) {
            const double delta = actual.m[index] - expected.m[index];
            same = same && delta < MatrixTolerance && delta > -MatrixTolerance;
        }

        return same;
    });
    REQUIRE(exact);
    CHECK(exact.Value());
    const ObjectHandle attachedRoot = env.RootOf(attached);
    auto placed = world.With<SceneComponent>(attachedRoot, [&](SceneComponent& value) noexcept {
        const Vec3d at = value.WorldLocation();
        return value.Parent() == parentRoot && value.RelativeTransform().translation == Vec3d() &&
               at.x == 0.0 && at.y == 5.0 && at.z == 30.0;
    });
    REQUIRE(placed);
    CHECK(placed.Value());

    REQUIRE(world.DestroyActor(tilted));
    REQUIRE(env.Frame());
    CHECK(world.GetComponentAnchor(tiltedRoot).Error() == ErrorCode::NotFound);
    CHECK(world.GetComponentAnchor(attachedRoot));
    REQUIRE(world.Shutdown());
}

// 앵커 frame 편입(Docs/Design/Prefab 15.27절 PF6d2): rootFrames의 Actor frame은 Anchor 구간에서
// 앵커 frame이 되어 월드 행렬 = 상대 × frame × 앵커이고(회전 뒤 비균일 scale의 shear도 정확), Bake
// 구간에서는 TryFromMatrix(상대 × frame × transform)로 굽는다(shear면 Unsupported·
// BakeNotRepresentable). 항등 frame은 항목을 두지 않는다. 길이가 다르거나 None 구간에 항등이 아닌
// frame이 있으면 InvalidArgument다.
TEST(World_AdoptActorsRootFrames) {
    AdoptWorld env(10);
    REQUIRE(env.Ready());
    World& world = *env.world;
    // 안쪽: z축 0.7 rad 회전·(10, 0, 0), 바깥: 비균일 scale (1, 3, 1)·(100, 0, 0) — shear.
    Transform inner;
    inner.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7).Value();
    inner.translation = Vec3d(10.0, 0.0, 0.0);
    Transform outer;
    outer.translation = Vec3d(100.0, 0.0, 0.0);
    outer.scale = Vec3d(1.0, 3.0, 1.0);
    const Transform shearChain[] = {inner, outer};
    auto shear = MakeComponentAnchorFrame(shearChain);
    REQUIRE(shear);
    REQUIRE(!shear.Value().identity);
    Transform uniformOuter = outer;
    uniformOuter.scale = Vec3d(2.0, 2.0, 2.0);
    const Transform uniformChain[] = {inner, uniformOuter};
    auto uniform = MakeComponentAnchorFrame(uniformChain);
    REQUIRE(uniform);
    Transform instance;
    instance.translation = Vec3d(0.0, 0.0, 50.0);
    Transform relative;
    relative.translation = Vec3d(5.0, 0.0, 0.0);
    auto prepare = [&](RootRef<Object>* held) noexcept {
        if (!env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held)) {
            return ObjectHandle{};
        }

        const ObjectHandle root = env.RootOf(held[0].Handle());
        const bool set = world
                             .With<SceneComponent>(root,
                                                   [&](SceneComponent& value) noexcept {
                                                       return value.SetRelativeTransform(relative);
                                                   })
                             .IsOk();
        return set ? root : ObjectHandle{};
    };

    // 앵커: 월드 행렬 = 상대 × frame × 앵커, 앵커는 인스턴스 transform 그대로.
    {
        RootRef<Object> held[1];
        const ObjectHandle root = prepare(held);
        REQUIRE(!root.IsNull());
        const Guid ids[] = {Guid{0xE4, 1}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = ActorAdoptTransform::Anchor;
        group.transform = instance;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options = Options(ids, groups);
        const ComponentAnchorFrame frames[] = {shear.Value()};
        options.rootFrames = frames;
        REQUIRE(world.AdoptActors(held, options));
        auto anchor = world.GetComponentAnchor(root);
        REQUIRE(anchor);
        CHECK(anchor.Value().translation == instance.translation);
        auto frame = world.GetComponentAnchorFrame(root);
        REQUIRE(frame);
        CHECK(!frame.Value().identity);
        auto exact = world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
            const Mat4d expected = relative.ToMatrix() * shear.Value().matrix * instance.ToMatrix();
            const Mat4d actual = value.WorldMatrix();
            bool same = value.RelativeTransform().translation == relative.translation;
            for (usize index = 0; index < 16; ++index) {
                const double delta = actual.m[index] - expected.m[index];
                same = same && delta < MatrixTolerance && delta > -MatrixTolerance;
            }

            return same;
        });
        REQUIRE(exact);
        CHECK(exact.Value());
    }

    // 항등 frame: 항목 없음(GetComponentAnchorFrame은 항등).
    {
        RootRef<Object> held[1];
        const ObjectHandle root = prepare(held);
        REQUIRE(!root.IsNull());
        const Guid ids[] = {Guid{0xE4, 2}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = ActorAdoptTransform::Anchor;
        group.transform = instance;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options = Options(ids, groups);
        const ComponentAnchorFrame frames[] = {ComponentAnchorFrame{}};
        options.rootFrames = frames;
        REQUIRE(world.AdoptActors(held, options));
        auto frame = world.GetComponentAnchorFrame(root);
        REQUIRE(frame);
        CHECK(frame.Value().identity);
    }

    // 구움(균일 frame): relative = TryFromMatrix(상대 × frame × transform).
    {
        RootRef<Object> held[1];
        const ObjectHandle root = prepare(held);
        REQUIRE(!root.IsNull());
        const Guid ids[] = {Guid{0xE4, 3}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = ActorAdoptTransform::Bake;
        group.transform = instance;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options = Options(ids, groups);
        const ComponentAnchorFrame frames[] = {uniform.Value()};
        options.rootFrames = frames;
        REQUIRE(world.AdoptActors(held, options));
        auto expected = Transform::TryFromMatrix(relative.ToMatrix() * uniform.Value().matrix *
                                                 instance.ToMatrix());
        REQUIRE(expected);
        auto baked = world.With<SceneComponent>(
            root, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        REQUIRE(baked);
        const Vec3d delta = baked.Value().translation - expected.Value().translation;
        CHECK(delta.x < MatrixTolerance && delta.x > -MatrixTolerance &&
              delta.y < MatrixTolerance && delta.y > -MatrixTolerance &&
              delta.z < MatrixTolerance && delta.z > -MatrixTolerance);
        CHECK(world.GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    }

    // 구움(shear frame): Unsupported·BakeNotRepresentable, 장부에 없다.
    {
        RootRef<Object> held[1];
        const ObjectHandle root = prepare(held);
        REQUIRE(!root.IsNull());
        const ObjectHandle actor = held[0].Handle();
        const Guid ids[] = {Guid{0xE4, 4}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = ActorAdoptTransform::Bake;
        group.transform = instance;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options = Options(ids, groups);
        const ComponentAnchorFrame frames[] = {shear.Value()};
        options.rootFrames = frames;
        ActorAdoptFailure cause = ActorAdoptFailure::None;
        options.failureCause = &cause;
        auto adopted = world.AdoptActors(held, options);
        CHECK(!adopted && adopted.Error() == ErrorCode::Unsupported);
        CHECK(cause == ActorAdoptFailure::BakeNotRepresentable);
        CHECK(!world.GetActorState(actor));
    }

    // 길이 위반·None 구간의 항등 아닌 frame: InvalidArgument.
    for (const bool none : {false, true}) {
        RootRef<Object> held[1];
        const ObjectHandle root = prepare(held);
        REQUIRE(!root.IsNull());
        const ObjectHandle actor = held[0].Handle();
        const Guid ids[] = {Guid{0xE4, none ? 6u : 5u}};
        ActorAdoptGroup group = Group(1);
        group.transformMode = none ? ActorAdoptTransform::None : ActorAdoptTransform::Anchor;
        group.transform = instance;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options = Options(ids, groups);
        const ComponentAnchorFrame frames[] = {shear.Value(), shear.Value()};
        options.rootFrames = Span<const ComponentAnchorFrame>(frames, none ? 1 : 2);
        auto adopted = world.AdoptActors(held, options);
        CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
        CHECK(!world.GetActorState(actor));
    }

    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
}

// Level 클러스터: Commit 전에 PrepareActorCluster로 가입시키면 Actor와 선언 subobject가 소속이
// 되고, 레코드가 소속을 적어 뒤의 AddComponent도 가입한다.
TEST(World_AdoptActorsJoinsLevelCluster) {
    AdoptWorld env(6);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    RootRef<Object> held[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held, level, true));
    const ObjectHandle actor = held[0].Handle();
    const Guid ids[] = {Guid{0xF1, 1}};
    const ActorAdoptGroup groups[] = {Group(1)};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));
    auto member = world.Objects().InspectClusterMembership(world.Access(), actor);
    REQUIRE(member);
    CHECK(member.Value());
    auto rootMember = world.Objects().InspectClusterMembership(world.Access(), env.RootOf(actor));
    CHECK(rootMember && rootMember.Value());
    auto added = world.AddComponent<SceneComponent>(actor);
    REQUIRE(added);
    auto addedMember = world.Objects().InspectClusterMembership(world.Access(), added.Value());
    CHECK(addedMember && addedMember.Value());

    // 가입하지 않고 넣으면 클러스터 밖 일반 객체다(장부와 어긋나지 않는다).
    RootRef<Object> loose[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, loose));
    const ObjectHandle outside = loose[0].Handle();
    const Guid looseIds[] = {Guid{0xF1, 2}};
    REQUIRE(world.AdoptActors(loose, Options(looseIds, groups)));
    auto outsideMember = world.Objects().InspectClusterMembership(world.Access(), outside);
    CHECK(outsideMember && !outsideMember.Value());
    auto later = world.AddComponent<SceneComponent>(outside);
    REQUIRE(later);
    auto laterMember = world.Objects().InspectClusterMembership(world.Access(), later.Value());
    CHECK(laterMember && !laterMember.Value());
    REQUIRE(world.Shutdown());
}

// 외부 장부 칸: 레코드를 지울 때 한 번 통지한다(파괴·구간 실패·Shutdown — 둘째 칸 instance도
// 함께, Docs/Design/Prefab 14.5절). 묶기는 하나만이고, 풀면 칸이 0이 되어 통지가 없다.
TEST(World_ActorLedgerReleasedOnRecordRemoval) {
    AdoptWorld env(7);
    REQUIRE(env.Ready());
    World& world = *env.world;
    LedgerLog log;
    REQUIRE(world.BindActorLedger(&OnLedgerRelease, &log));
    CHECK(world.BindActorLedger(&OnLedgerRelease, &log).Error() == ErrorCode::AlreadyExists);
    CHECK(world.BindActorLedger(nullptr, nullptr).Error() == ErrorCode::InvalidArgument);

    RootRef<Object> held[3];
    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 3, held));
    const ObjectHandle kept = held[0].Handle();
    const ObjectHandle dropped = held[1].Handle();
    const ObjectHandle failing = held[2].Handle();
    REQUIRE(world.With<HookActor>(failing, [](HookActor& value) noexcept { value.fail = true; }));
    const Guid ids[] = {Guid{0x1E, 1}, Guid{0x1E, 2}, Guid{0x1E, 3}};
    ActorAdoptGroup survivors = Group(2);
    survivors.ledgerEntry = 5;
    survivors.ledgerInstance = 9;
    ActorAdoptGroup broken = Group(1);
    broken.ledgerEntry = 6;
    const ActorAdoptGroup groups[] = {survivors, broken};
    ResetEvents();
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));
    CHECK(world.GetActorLedgerEntry(kept) == 5);
    CHECK(world.GetActorLedgerEntry(dropped) == 5);
    CHECK(world.GetActorLedgerInstance(kept) == 9);
    CHECK(world.GetActorLedgerInstance(failing) == 0);
    // 구간 실패로 정리된 Actor는 레코드를 지울 때 통지한다(파괴 요청 때가 아니다).
    CHECK(log.count == 0);
    REQUIRE(env.Frame());
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == failing && log.entries[0] == 6 && log.instances[0] == 0);

    REQUIRE(world.DestroyActor(dropped));
    CHECK(log.count == 1);
    REQUIRE(env.Frame());
    REQUIRE(log.count == 2);
    CHECK(log.actors[1] == dropped && log.entries[1] == 5 && log.instances[1] == 9);

    // 칸 없는 Actor는 통지하지 않는다.
    auto plain = world.SpawnActor<SubobjectActor>();
    REQUIRE(plain);
    CHECK(world.GetActorLedgerEntry(plain.Value()) == 0);
    REQUIRE(world.Shutdown());
    // Shutdown의 전체 파괴도 통지한다.
    REQUIRE(log.count == 3);
    CHECK(log.actors[2] == kept && log.entries[2] == 5 && log.instances[2] == 9);
}

// Subsystem Initialize 구간(그 hook 깊이)에서는 장부를 묶을 수 있고, 그 안에서 spawn한 Actor의
// hook(더 깊은 hook)에서는 Busy다. Initialize 밖의 hook에서도 Busy다(12.2.3절 — PF5e3).
TEST(World_SubsystemInitializeBindsActorLedger) {
    ledgerInit = LedgerInitRecord{};
    const WorldSubsystemType subsystems[] = {
        MakeSubsystemType<WorldSubsystem, LedgerOwnerSubsystem>("LedgerOwner")};
    {
        AdoptWorld env(10, WorldKind::Game, subsystems);
        REQUIRE(env.Ready());
        CHECK(ledgerInit.nested == ErrorCode::Busy);
        CHECK(ledgerInit.direct == ErrorCode::None);
        World& world = *env.world;
        CHECK(world.BindActorLedger(&OnLedgerRelease, &ledgerInit.log).Error() ==
              ErrorCode::AlreadyExists);
        world.UnbindActorLedger();
        nestedAdopt = &BindFromHook;
        ledgerInit.nested = ErrorCode::None;
        REQUIRE(world.SpawnActor<HookActor>());
        CHECK(nestedAdopt == nullptr);
        CHECK(ledgerInit.nested == ErrorCode::Busy);
        REQUIRE(world.Shutdown());
    }
}

// 장부를 풀면 칸이 0이 되어 통지가 없다.
TEST(World_ActorLedgerUnbindClearsEntries) {
    AdoptWorld env(8);
    REQUIRE(env.Ready());
    World& world = *env.world;
    LedgerLog log;
    REQUIRE(world.BindActorLedger(&OnLedgerRelease, &log));
    RootRef<Object> held[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held));
    const ObjectHandle actor = held[0].Handle();
    const Guid ids[] = {Guid{0x2E, 1}};
    ActorAdoptGroup group = Group(1);
    group.ledgerEntry = 2;
    group.ledgerInstance = 4;
    const ActorAdoptGroup groups[] = {group};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));
    CHECK(world.GetActorLedgerInstance(actor) == 4);
    world.UnbindActorLedger();
    CHECK(world.GetActorLedgerEntry(actor) == 0);
    CHECK(world.GetActorLedgerInstance(actor) == 0);
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(env.Frame());
    CHECK(log.count == 0);
    REQUIRE(world.BindActorLedger(&OnLedgerRelease, &log));
    REQUIRE(world.Shutdown());
}

// DestroyLevel은 실행 중 생성 목록의 Actor도 파괴하고, 모두 정리된 뒤 Level을 회수한다.
TEST(World_DestroyLevelDestroysSpawnedActors) {
    AdoptWorld env(9);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto level = world.CreateLevel("Spawned");
    REQUIRE(level);
    RootRef<Object> held[2];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 2, held));
    const ObjectHandle a = held[0].Handle();
    const Guid ids[] = {Guid{0x3E, 1}, Guid{0x3E, 2}};
    const ActorAdoptGroup groups[] = {Group(2)};
    ActorAdoptOptions options = Options(ids, groups);
    options.level = level.Value();
    REQUIRE(world.AdoptActors(held, options));
    CHECK(world.GetActorLevel(a).Value() == level.Value());
    REQUIRE(world.DestroyLevel(level.Value()));
    CHECK(world.GetActorState(a).Value() == ActorState::PendingDestroy);
    REQUIRE(env.Frame());
    CHECK(!world.GetActorState(a));
    CHECK(!world.HasLevel(level.Value()));
    REQUIRE(world.Shutdown());
}

// 클라이언트 World의 묶음 편입이다(엔진 런타임 44.9절). 복제로 받은 묶음은 OnAwake부터 권한이 없고,
// 처음부터 가진 복제 Component도 센다.
TEST(World_AdoptActorsDecidesAuthorityBeforeHooks) {
    AdoptWorld env(21);
    REQUIRE(env.Ready());
    World& world = *env.world;
    world.SetHasAuthority(false);
    RootRef<Object> held[1];
    const Guid ids[] = {Guid{0x4E, 1}, Guid{0x4E, 2}, Guid{0x4E, 3}, Guid{0x4E, 4}};
    const ActorAdoptGroup groups[] = {Group(1)};
    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 1, held));
    const ObjectHandle local = held[0].Handle();
    REQUIRE(world.AdoptActors(held, Options(Span<const Guid>(ids, 1), groups)));
    CHECK(HookActor::awakeAuthority && world.HasActorAuthority(local));

    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 1, held));
    const ObjectHandle received = held[0].Handle();
    ActorAdoptOptions options = Options(Span<const Guid>(ids + 1, 1), groups);
    options.received = true;
    REQUIRE(world.AdoptActors(held, options));
    CHECK(!HookActor::awakeAuthority && !world.HasActorAuthority(received));

    REQUIRE(env.Build(ObjectTypeIdOf<ReplicatedPartActor>(), 1, held));
    const ObjectHandle mixed = held[0].Handle();
    REQUIRE(world.AdoptActors(held, Options(Span<const Guid>(ids + 2, 1), groups)));
    CHECK(!world.HasActorAuthority(mixed) && !world.IsReplicatedClass(mixed));

    REQUIRE(env.Build(ObjectTypeIdOf<ReplicatedActor>(), 1, held));
    const ObjectHandle replicated = held[0].Handle();
    REQUIRE(world.AdoptActors(held, Options(Span<const Guid>(ids + 3, 1), groups)));
    CHECK(!world.HasActorAuthority(replicated) && world.IsReplicatedClass(replicated));
    REQUIRE(world.Shutdown());
}

// Placed 목록은 편집 World만이다: 영속 actors 끝에 붙고(순서를 지켜 뗀다) 게임 hook이 없다.
TEST(World_AdoptActorsPlacedOnlyInEditor) {
    AdoptWorld env(10, WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto direct = world.SpawnActor<SubobjectActor>();
    REQUIRE(direct);
    RootRef<Object> held[2];
    REQUIRE(env.Build(ObjectTypeIdOf<HookActor>(), 2, held));
    const ObjectHandle a = held[0].Handle();
    const ObjectHandle b = held[1].Handle();
    const Guid ids[] = {Guid{0x4E, 1}, Guid{0x4E, 2}};
    const ActorAdoptGroup groups[] = {Group(2)};
    ActorAdoptOptions options = Options(ids, groups);
    options.list = ActorAdoptList::Placed;
    ResetEvents();
    REQUIRE(world.AdoptActors(held, options));
    CHECK(EventsAre(""));
    auto lists = world.With<Level>(world.PersistentLevel(), [&](Level& value) noexcept {
        // 0번 WorldSettings·직접 Spawn한 Actor 뒤에 붙는다.
        return value.Actors().Size() == 4 && value.Actors()[2] == a && value.Actors()[3] == b &&
               value.SpawnedActors().Size() == 0;
    });
    REQUIRE(lists);
    CHECK(lists.Value());
    CHECK(world.GetActorState(a).Value() == ActorState::Initialized);
    REQUIRE(world.DestroyActor(a));
    REQUIRE(env.Frame());
    auto ordered = world.With<Level>(world.PersistentLevel(), [&](Level& value) noexcept {
        return value.Actors().Size() == 3 && value.Actors()[1] == direct.Value() &&
               value.Actors()[2] == b;
    });
    REQUIRE(ordered);
    CHECK(ordered.Value());
    REQUIRE(world.Shutdown());
}

// 부착 부모는 같은 구간 안이어야 한다: 다른 구간(다른 인스턴스)의 Component에 붙은 root는 거부한다.
TEST(World_AdoptActorsCrossGroupAttachRejected) {
    AdoptWorld env(11);
    REQUIRE(env.Ready());
    World& world = *env.world;
    RootRef<Object> held[2];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 2, held));
    const ObjectHandle a = held[0].Handle();
    const ObjectHandle b = held[1].Handle();
    const ObjectHandle parent = env.RootOf(a);
    REQUIRE(detail::LevelGraphTestAccess::SetAttachParent(world, env.RootOf(b), parent, {}));
    const Guid ids[] = {Guid{0x5E, 1}, Guid{0x5E, 2}};
    const ActorAdoptGroup split[] = {Group(1), Group(1)};
    auto adopted = world.AdoptActors(held, Options(ids, split));
    CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
    CHECK(!world.GetActorState(a) && !world.GetActorState(b));
    REQUIRE(world.Shutdown());
}

// 소속 판정: 실행 중 생성 목록의 Actor와 그 아래 객체는 ExpandedPrefab이다(Prefab D22 — 저장 검사가
// 강한 참조만 위반으로 본다).
TEST(World_LevelMembershipClassifiesExpandedPrefab) {
    AdoptWorld env(12);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto direct = world.SpawnActor<SubobjectActor>();
    REQUIRE(direct);
    RootRef<Object> held[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held));
    const ObjectHandle expanded = held[0].Handle();
    const Guid ids[] = {Guid{0x6E, 1}};
    const ActorAdoptGroup groups[] = {Group(1)};
    REQUIRE(world.AdoptActors(held, Options(ids, groups)));
    LevelMembershipMap membership(env.allocator);
    REQUIRE(membership.Build(world.Objects(), world.Access(), world.PersistentLevel()));
    auto placed = membership.Classify(world.Objects(), world.Access(), direct.Value());
    CHECK(placed && placed.Value() == LevelMembership::Member);
    auto actor = membership.Classify(world.Objects(), world.Access(), expanded);
    CHECK(actor && actor.Value() == LevelMembership::ExpandedPrefab);
    auto inner = membership.Classify(world.Objects(), world.Access(), env.RootOf(expanded));
    CHECK(inner && inner.Value() == LevelMembership::ExpandedPrefab);
    REQUIRE(world.Shutdown());
}

// 장부 밖 정리: 바깥 생성 허가로 만들어 Commit했지만 편입하지 않은 묶음은 DiscardUnadopted가
// 부분 트리 노드(클러스터에 가입한 선언 subobject 포함)마다 파괴 요청하고 root를 비운다. 이미
// 장부에 든 Actor는 파괴하지 않는다(Log Error).
TEST(World_DiscardUnadoptedReleasesSubtree) {
    AdoptWorld env(14);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    RootRef<Object> held[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, held, level, true));
    const ObjectHandle actor = held[0].Handle();
    const ObjectHandle root = env.RootOf(actor);
    REQUIRE(!root.IsNull());
    world.DiscardUnadopted(held);
    CHECK(held[0].Handle().IsNull());
    // 클러스터 소속까지 회수된다(root만 놓았다면 소속 subobject가 Level과 함께 남는다).
    world.RequestFullCollection();
    for (uint32 frame = 0; frame < DiscardReclaimFrames; ++frame) {
        REQUIRE(env.Frame());
    }

    CHECK(world.Objects().InspectLifecycle(world.Access(), actor).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.Objects().InspectLifecycle(world.Access(), root).Error() == ErrorCode::StaleHandle);

    RootRef<Object> adopted[1];
    REQUIRE(env.Build(ObjectTypeIdOf<SubobjectActor>(), 1, adopted));
    const ObjectHandle kept = adopted[0].Handle();
    const Guid ids[] = {Guid{0xD1, 1}};
    const ActorAdoptGroup groups[] = {Group(1)};
    REQUIRE(world.AdoptActors(adopted, Options(ids, groups)));
    RootRef<Object> pinned[1];
    auto pin = world.Objects().TryPin<Object>(world.Access(), kept);
    REQUIRE(pin);
    pinned[0] = Move(pin.Value());
    world.DiscardUnadopted(pinned);
    CHECK(pinned[0].Handle().IsNull());
    CHECK(world.GetActorState(kept).Value() == ActorState::Initialized);
    // 편입한 Actor의 Component도 파괴하지 않는다.
    const ObjectHandle keptRoot = env.RootOf(kept);
    auto componentPin = world.Objects().TryPin<Object>(world.Access(), keptRoot);
    REQUIRE(componentPin);
    pinned[0] = Move(componentPin.Value());
    world.DiscardUnadopted(pinned);
    CHECK(pinned[0].Handle().IsNull());
    CHECK(env.RootOf(kept) == keptRoot);
    CHECK(world.Objects().InspectLifecycle(world.Access(), keptRoot).IsOk());
    REQUIRE(world.Shutdown());
}

} // namespace world_actor_adoption_tests_file
