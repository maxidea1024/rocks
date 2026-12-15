#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 재생성 자리 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.75절 EI6c6a1): 새 Actor가 옛
// Actor의 목록·출처·Level 순서(편집 World)·외부 장부 칸을 잇고, 만들지 못한 Actor의 장부 칸은
// 자리를 놓을 때 한 번 release한다.
using namespace rocks;
namespace world_actor_regeneration_slot_tests_file {

namespace {

constexpr uint32 MaxSlotActors = 8;
constexpr double SlotFrameSeconds = 1.0 / 60.0;

struct SlotLedgerLog {
    ObjectHandle actors[MaxSlotActors];
    uint32 entries[MaxSlotActors] = {};
    uint32 instances[MaxSlotActors] = {};
    uint32 count = 0;
};

void SlotLedgerRelease(ObjectHandle actor, uint32 entry, uint32 instance, void* user) noexcept {
    auto* log = static_cast<SlotLedgerLog*>(user);
    if (log->count < MaxSlotActors) {
        log->actors[log->count] = actor;
        log->entries[log->count] = entry;
        log->instances[log->count] = instance;
    }

    ++log->count;
}

struct SlotWorld {
    explicit SlotWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "RegenerationSlots";
        desc.context = {0x534c4f54ull, 1u};
        desc.timeStep = {SlotFrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SlotWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    // count개 Actor를 origin 출처로 만들어 out에 쥔다(AdoptActors 입력).
    bool Build(usize count, ObjectOrigin origin, RootRef<Object>* out) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit || count > MaxSlotActors) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        if (origin != ObjectOrigin::Default && !context.Value()->SetCreationOrigin(origin)) {
            return false;
        }

        ObjectHandle roots[MaxSlotActors];
        for (usize index = 0; index < count; ++index) {
            auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<Actor>());
            if (!actor) {
                return false;
            }

            roots[index] = actor.Value();
        }

        return context.Value()
            ->Commit(Span<const ObjectHandle>(roots, count), Span<RootRef<Object>>(out, count))
            .IsOk();
    }

    // 영속 Level의 actors(spawned면 spawnedActors) 순서대로 Entity Guid를 out에 담는다(실패면 0).
    usize ListEntities(bool spawned, Guid* out) noexcept {
        usize count = 0;
        auto read = world->With<Level>(world->PersistentLevel(), [&](Level& level) noexcept {
            const Span<const ObjectHandle> list = spawned ? level.SpawnedActors() : level.Actors();
            for (const ObjectHandle actor : list) {
                if (count < MaxSlotActors) {
                    out[count++] = world->GetEntityId(actor);
                }
            }
        });
        return read ? count : 0;
    }

    ObjectOrigin OriginOf(ObjectHandle object) noexcept {
        auto origin = world->Objects().GetOrigin(world->Access(), object);
        return origin ? origin.Value() : ObjectOrigin::ClassSubobject;
    }

    bool Frame() noexcept {
        return world->Tick(SlotFrameSeconds).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// olds를 한 묶음으로 재생성한다: 모두 기록 → 끝내기 → order 순서로 만들기(order에 없는 것은 잃은
// Actor다) → 생성 끝 → 자리 놓기. fresh[i]는 olds[i]의 새 Actor다(만들지 않았으면 null).
bool RegenerateSlotBatch(SlotWorld& env, Span<const ObjectHandle> olds, Span<const usize> order,
                         ObjectHandle* fresh) noexcept {
    World& world = *env.world;
    Array<ActorRegenerationRecord> records(env.allocator);
    if (!records.TryReserve(olds.Size())) {
        return false;
    }

    for (const ObjectHandle old : olds) {
        auto added = records.TryEmplaceBack(env.allocator);
        if (!added || !world.CaptureActorRegeneration(old, *added.Value())) {
            return false;
        }
    }

    if (!world.EndActorsForRegeneration(olds)) {
        return false;
    }

    for (usize index = 0; index < olds.Size(); ++index) {
        fresh[index] = ObjectHandle{};
    }

    for (const usize index : order) {
        auto spawned = world.SpawnActorForRegeneration(records[index].type, records[index]);
        if (!spawned) {
            return false;
        }

        fresh[index] = spawned.Value();
    }

    for (const usize index : order) {
        if (!world.FinishSpawning(fresh[index])) {
            return false;
        }
    }

    for (const ObjectHandle old : olds) {
        world.ReleaseRegenerationSlot(old);
    }

    return true;
}

} // namespace

// 편집 World의 Level 순서는 저장 값이다: 이웃한 둘(B·C)과 떨어진 하나(E)를 역순으로 만들어도
// 순서가 그대로이고, 같은 묶음에서 잃은 Actor(B)가 있어도 남은 Actor의 순서가 그대로다.
TEST(ActorRegeneration_EditWorldKeepsLevelOrder) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    ObjectHandle actors[5];
    Guid ids[5];
    for (usize index = 0; index < 5; ++index) {
        auto spawned = world.SpawnActor<Actor>();
        REQUIRE(spawned);
        actors[index] = spawned.Value();
        ids[index] = world.GetEntityId(spawned.Value());
    }

    const ObjectHandle olds[] = {actors[1], actors[2], actors[4]};
    const usize reverse[] = {2, 1, 0};
    ObjectHandle fresh[3];
    REQUIRE(RegenerateSlotBatch(env, olds, reverse, fresh));
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(listed[index] == ids[index]);
    }

    CHECK(world.FindActorByEntityId(ids[1]) == fresh[0]);
    CHECK(world.FindActorByEntityId(ids[4]) == fresh[2]);
    CHECK(env.OriginOf(fresh[0]) == ObjectOrigin::Default);

    // B·D를 끝내고 D만 만든다(B는 잃었다).
    const ObjectHandle second[] = {fresh[0], actors[3]};
    const usize onlyLast[] = {1};
    ObjectHandle again[2];
    REQUIRE(RegenerateSlotBatch(env, second, onlyLast, again));
    CHECK(again[0].IsNull());
    REQUIRE(env.ListEntities(false, listed) == 4);
    CHECK(listed[0] == ids[0]);
    CHECK(listed[1] == ids[2]);
    CHECK(listed[2] == ids[3]);
    CHECK(listed[3] == ids[4]);
    CHECK(world.FindActorByEntityId(ids[1]).IsNull());
    REQUIRE(world.Shutdown());
}

// 새 Actor는 옛 목록과 출처를 잇는다: 게임 World의 배치 Actor(시작 전 생성 — actors·Default)는
// 실행 중 생성(spawnedActors·Runtime)이 되지 않고, 실행 중 생성 Actor는 그대로 실행 중 생성이다.
TEST(ActorRegeneration_GameWorldKeepsListAndOrigin) {
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto placed = world.SpawnActor<Actor>();
    REQUIRE(placed);
    REQUIRE(world.BeginPlay());
    auto runtime = world.SpawnActor<Actor>();
    REQUIRE(runtime);
    CHECK(env.OriginOf(placed.Value()) == ObjectOrigin::Default);
    CHECK(env.OriginOf(runtime.Value()) == ObjectOrigin::Runtime);
    const Guid placedId = world.GetEntityId(placed.Value());
    const Guid runtimeId = world.GetEntityId(runtime.Value());

    const ObjectHandle olds[] = {placed.Value(), runtime.Value()};
    const usize order[] = {0, 1};
    ObjectHandle fresh[2];
    REQUIRE(RegenerateSlotBatch(env, olds, order, fresh));
    CHECK(env.OriginOf(fresh[0]) == ObjectOrigin::Default);
    CHECK(env.OriginOf(fresh[1]) == ObjectOrigin::Runtime);
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 1);
    CHECK(listed[0] == placedId);
    REQUIRE(env.ListEntities(true, listed) == 1);
    CHECK(listed[0] == runtimeId);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
}

// 편집 World의 prefab 노드·인스턴스 추가 Actor(편입 Placed)는 출처를 잇는다(수집이 원형 노드로
// 본다).
TEST(ActorRegeneration_EditWorldKeepsPrefabOrigins) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    RootRef<Object> node[1];
    RootRef<Object> added[1];
    REQUIRE(env.Build(1, ObjectOrigin::PrefabNode, node));
    REQUIRE(env.Build(1, ObjectOrigin::InstanceAdded, added));
    const ObjectHandle nodeActor = node[0].Handle();
    const ObjectHandle addedActor = added[0].Handle();
    for (RootRef<Object>* held : {node, added}) {
        ActorAdoptGroup group;
        group.actorCount = 1;
        const Guid id[] = {Guid{0x5107, held == node ? 1u : 2u}};
        ActorAdoptOptions options;
        options.entityIds = id;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.list = ActorAdoptList::Placed;
        REQUIRE(world.AdoptActors(Span<RootRef<Object>>(held, 1), options));
    }

    const ObjectHandle olds[] = {nodeActor, addedActor};
    const usize order[] = {1, 0};
    ObjectHandle fresh[2];
    REQUIRE(RegenerateSlotBatch(env, olds, order, fresh));
    CHECK(env.OriginOf(fresh[0]) == ObjectOrigin::PrefabNode);
    CHECK(env.OriginOf(fresh[1]) == ObjectOrigin::InstanceAdded);
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 2);
    CHECK(listed[0] == (Guid{0x5107, 1u}));
    CHECK(listed[1] == (Guid{0x5107, 2u}));
    REQUIRE(world.Shutdown());
}

// 외부 장부 칸: 새 Actor가 칸을 잇고 옛 레코드 삭제는 release하지 않는다. 만들지 못한 Actor는
// 자리를 놓을 때 한 번 release하고, 장부를 풀었으면 release가 없다.
TEST(ActorRegeneration_CarriesLedgerCells) {
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    SlotLedgerLog log;
    REQUIRE(world.BindActorLedger(&SlotLedgerRelease, &log));
    RootRef<Object> held[3];
    REQUIRE(env.Build(3, ObjectOrigin::Default, held));
    const ObjectHandle adopted[] = {held[0].Handle(), held[1].Handle(), held[2].Handle()};
    ActorAdoptGroup group;
    group.actorCount = 3;
    group.ledgerEntry = 5;
    group.ledgerInstance = 9;
    const Guid ids[] = {Guid{0x1ED, 1}, Guid{0x1ED, 2}, Guid{0x1ED, 3}};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    REQUIRE(world.AdoptActors(held, options));
    REQUIRE(world.BeginPlay());

    const ObjectHandle kept[] = {adopted[0]};
    const usize first[] = {0};
    ObjectHandle fresh[1];
    REQUIRE(RegenerateSlotBatch(env, kept, first, fresh));
    CHECK(world.GetActorLedgerEntry(fresh[0]) == 5);
    CHECK(world.GetActorLedgerInstance(fresh[0]) == 9);
    REQUIRE(env.Frame());
    CHECK(log.count == 0);

    // 만들지 못한 Actor: 자리를 놓을 때 옛 handle로 한 번이다.
    const ObjectHandle lost[] = {adopted[1]};
    ObjectHandle none[1];
    REQUIRE(RegenerateSlotBatch(env, lost, Span<const usize>(), none));
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == adopted[1]);
    CHECK(log.entries[0] == 5);
    CHECK(log.instances[0] == 9);
    world.ReleaseRegenerationSlot(adopted[1]);
    CHECK(log.count == 1);

    // 끝낸 뒤 장부를 풀면 놓아도 release가 없다.
    ActorRegenerationRecord record(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(adopted[2], record));
    const ObjectHandle unbound[] = {adopted[2]};
    REQUIRE(world.EndActorsForRegeneration(unbound));
    world.UnbindActorLedger();
    world.ReleaseRegenerationSlot(adopted[2]);
    CHECK(log.count == 1);
    REQUIRE(env.Frame());
    CHECK(log.count == 1);
    REQUIRE(world.Shutdown());
}

// 자리 없는 Spawn: 옛 Actor가 살아 있으면 AlreadyExists, 재생성 끝내기로 끝내지 않았으면(보통 파괴)
// InvalidArgument다. 놓지 않은 자리(앞 묶음이 놓지 않았다)는 다음 끝내기가 놓고 새 자리를 만든다.
TEST(ActorRegeneration_SpawnNeedsSlot) {
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    REQUIRE(world.BeginPlay());
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    ActorRegenerationRecord record(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(plain.Value(), record));
    CHECK(world.SpawnActorForRegeneration(record.type, record).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.DestroyActor(plain.Value()));
    REQUIRE(env.Frame());
    CHECK(world.SpawnActorForRegeneration(record.type, record).Error() ==
          ErrorCode::InvalidArgument);

    // 놓지 않은 자리: 만든 뒤 놓지 않고 다시 끝낸다.
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(world.CaptureActorRegeneration(actor.Value(), record));
    const ObjectHandle first[] = {actor.Value()};
    REQUIRE(world.EndActorsForRegeneration(first));
    auto made = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(made);
    CHECK(world.SpawnActorForRegeneration(record.type, record).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.FinishSpawning(made.Value()));
    REQUIRE(world.CaptureActorRegeneration(made.Value(), record));
    const ObjectHandle second[] = {made.Value()};
    REQUIRE(world.EndActorsForRegeneration(second));
    auto again = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(again);
    REQUIRE(world.FinishSpawning(again.Value()));
    world.ReleaseRegenerationSlot(made.Value());
    CHECK(world.FindActorByEntityId(record.entityGuid) == again.Value());
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
}

} // namespace world_actor_regeneration_slot_tests_file
