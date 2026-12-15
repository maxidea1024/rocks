#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 재생성 자리 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.75절 EI6c6a1·32.76절
// EI6c6a2): 새 Actor가 옛 Actor의 목록·출처·Level 순서(편집 World)·외부 장부 칸·root 앵커를 잇고,
// 만들지 못한 Actor의 장부 칸은 자리를 놓을 때 한 번 release한다. 묶음이 겹쳐도 순서가 맞고, 새
// component는 옛 이름·출처·앵커를 잇는다.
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

    bool NameOf(ObjectHandle object, String& out) noexcept {
        return world->Objects().GetName(world->Access(), object, out).IsOk();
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

// 재생성 묶음의 옛 → 새 짝이다(RestoreActorRegeneration·RestoreComponentRegeneration의 remap).
struct SlotRemapPairs {
    ObjectHandle olds[MaxSlotActors];
    ObjectHandle news[MaxSlotActors];
    usize count = 0;

    void Add(ObjectHandle old, ObjectHandle fresh) noexcept {
        if (count < MaxSlotActors) {
            olds[count] = old;
            news[count] = fresh;
            ++count;
        }
    }
};

ObjectHandle SlotRemap(void* user, ObjectHandle old) noexcept {
    const auto* pairs = static_cast<const SlotRemapPairs*>(user);
    for (usize index = 0; index < pairs->count; ++index) {
        if (pairs->olds[index] == old) {
            return pairs->news[index];
        }
    }

    return old;
}

// component 하나를 재생성하고 새 component를 돌려준다(실패면 null).
ObjectHandle RegenerateSlotComponent(SlotWorld& env, ObjectHandle old) noexcept {
    World& world = *env.world;
    ComponentRegenerationRecord record(env.allocator);
    if (!world.CaptureComponentRegeneration(old, record)) {
        return {};
    }

    const ObjectHandle batch[] = {old};
    if (!world.EndComponentsForRegeneration(batch)) {
        return {};
    }

    auto added = world.AddComponentForRegeneration(record.actor, record.type, record);
    if (!added) {
        return {};
    }

    SlotRemapPairs pairs;
    pairs.Add(old, added.Value());
    if (!world.RestoreComponentRegeneration(added.Value(), record, &SlotRemap, &pairs) ||
        !world.FinishComponentRegeneration(added.Value())) {
        return {};
    }

    return added.Value();
}

// 앵커 시험의 frame이다(안쪽 경로 transform이 비균일 scale — 행렬과 성분 값이 다르다).
Result<ComponentAnchorFrame> MakeSlotAnchorFrame() noexcept {
    Transform inner;
    inner.translation = Vec3d(0, 5, 0);
    inner.scale = Vec3d(2, 1, 1);
    Transform outer;
    outer.translation = Vec3d(10, 0, 0);
    const Transform chain[] = {inner, outer};
    return MakeComponentAnchorFrame(chain);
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

// 겹친 묶음(32.76절 c6a2-D3): 앞 묶음이 끝낸 Actor의 자리가 열린 채 다음 묶음이 같은 Level의
// Actor를 끝내도 어느 순서로 만들든 원래 순서다. 새는 자리(만들지도 놓지도 않은 Actor — 그 Actor는
// 빠진다)가 있어도 다음 묶음의 순서가 맞고, Shutdown이 그 자리를 놓는다.
TEST(ActorRegeneration_InterleavedBatchesKeepOrder) {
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

    const auto spawn = [&world](const ActorRegenerationRecord& record) noexcept {
        auto spawned = world.SpawnActorForRegeneration(record.type, record);
        return spawned && world.FinishSpawning(spawned.Value()) ? spawned.Value() : ObjectHandle{};
    };
    Guid listed[MaxSlotActors];
    for (const bool laterFirst : {true, false}) {
        ActorRegenerationRecord first(env.allocator);
        ActorRegenerationRecord second(env.allocator);
        const ObjectHandle firstBatch[] = {actors[1]};
        const ObjectHandle secondBatch[] = {actors[2]};
        REQUIRE(world.CaptureActorRegeneration(actors[1], first));
        REQUIRE(world.EndActorsForRegeneration(firstBatch));
        REQUIRE(world.CaptureActorRegeneration(actors[2], second));
        REQUIRE(world.EndActorsForRegeneration(secondBatch));
        const ObjectHandle early = laterFirst ? spawn(second) : spawn(first);
        const ObjectHandle late = laterFirst ? spawn(first) : spawn(second);
        REQUIRE(!early.IsNull());
        REQUIRE(!late.IsNull());
        world.ReleaseRegenerationSlot(firstBatch[0]);
        world.ReleaseRegenerationSlot(secondBatch[0]);
        actors[1] = laterFirst ? late : early;
        actors[2] = laterFirst ? early : late;
        REQUIRE(env.ListEntities(false, listed) == 5);
        for (usize index = 0; index < 5; ++index) {
            CHECK(listed[index] == ids[index]);
        }
    }

    // 새는 자리: actors[1]을 끝내고 만들지도 놓지도 않는다. 다음 묶음(actors[3])은 원래 자리다.
    ActorRegenerationRecord leaked(env.allocator);
    const ObjectHandle leakBatch[] = {actors[1]};
    REQUIRE(world.CaptureActorRegeneration(actors[1], leaked));
    REQUIRE(world.EndActorsForRegeneration(leakBatch));
    const ObjectHandle later[] = {actors[3]};
    const usize only[] = {0};
    ObjectHandle fresh[1];
    REQUIRE(RegenerateSlotBatch(env, later, only, fresh));
    CHECK(world.FindActorByEntityId(ids[3]) == fresh[0]);
    REQUIRE(env.ListEntities(false, listed) == 4);
    CHECK(listed[0] == ids[0]);
    CHECK(listed[1] == ids[2]);
    CHECK(listed[2] == ids[3]);
    CHECK(listed[3] == ids[4]);
    REQUIRE(world.Shutdown());
}

// 편집 World의 spawnedActors Actor와 actors Actor를 한 묶음으로 재생성한다: spawnedActors 자리는
// actors의 끼울 번호 계산에 들지 않는다(그 앞 자리 번호여도).
TEST(ActorRegeneration_EditWorldMixedLists) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    RootRef<Object> held[1];
    REQUIRE(env.Build(1, ObjectOrigin::Default, held));
    const ObjectHandle transient = held[0].Handle();
    ActorAdoptGroup group;
    group.actorCount = 1;
    const Guid transientId[] = {Guid{0x5107, 9u}};
    ActorAdoptOptions options;
    options.entityIds = transientId;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    options.list = ActorAdoptList::Spawned;
    REQUIRE(world.AdoptActors(Span<RootRef<Object>>(held, 1), options));
    ObjectHandle placed[3];
    Guid ids[3];
    for (usize index = 0; index < 3; ++index) {
        auto spawned = world.SpawnActor<Actor>();
        REQUIRE(spawned);
        placed[index] = spawned.Value();
        ids[index] = world.GetEntityId(spawned.Value());
    }

    const ObjectHandle olds[] = {transient, placed[1]};
    const usize placedFirst[] = {1, 0};
    ObjectHandle fresh[2];
    REQUIRE(RegenerateSlotBatch(env, olds, placedFirst, fresh));
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(listed[index] == ids[index]);
    }

    REQUIRE(env.ListEntities(true, listed) == 1);
    CHECK(listed[0] == transientId[0]);
    REQUIRE(world.Shutdown());
}

// 놓지 않은 자리(32.76절 c6a2-D4): Shutdown이 Error 로그 뒤 장부 칸을 한 번 release하고, 그 뒤
// 놓기는 아무것도 하지 않는다.
TEST(ActorRegeneration_ShutdownReleasesOpenSlot) {
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    SlotLedgerLog log;
    REQUIRE(world.BindActorLedger(&SlotLedgerRelease, &log));
    RootRef<Object> held[1];
    REQUIRE(env.Build(1, ObjectOrigin::Default, held));
    const ObjectHandle adopted = held[0].Handle();
    ActorAdoptGroup group;
    group.actorCount = 1;
    group.ledgerEntry = 5;
    group.ledgerInstance = 9;
    const Guid ids[] = {Guid{0x1ED, 7}};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    REQUIRE(world.AdoptActors(held, options));
    REQUIRE(world.BeginPlay());
    ActorRegenerationRecord record(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(adopted, record));
    const ObjectHandle batch[] = {adopted};
    REQUIRE(world.EndActorsForRegeneration(batch));
    CHECK(log.count == 0);
    REQUIRE(world.Shutdown());
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == adopted);
    CHECK(log.entries[0] == 5);
    CHECK(log.instances[0] == 9);
    world.ReleaseRegenerationSlot(adopted);
    CHECK(log.count == 1);
}

// 단독 component 재생성(32.75절 c6a-D3·c6a-D5): 새 component가 옛 이름·출처·앵커·앵커 frame을
// 잇는다. 둘째만 재생성해 이름 번호 사이가 비어도 그 이름이다. 시작한 게임 World의 Static root
// 앵커도 되산다(생성 중 — 등록 전이라 이동 검사 밖이다).
TEST(ActorRegeneration_ComponentKeepsNameOriginAnchor) {
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    REQUIRE(world.With<Actor>(actor.Value(), [&root](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }));
    auto frame = MakeSlotAnchorFrame();
    REQUIRE(frame);
    Transform anchor;
    anchor.translation = Vec3d(100, 0, 0);
    REQUIRE(world.SetComponentAnchor(root.Value(), anchor, frame.Value()));
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        scene.SetMobility(ComponentMobility::Static);
    }));
    REQUIRE(world.BeginPlay());
    auto extra = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(extra);
    const ObjectOrigin rootOrigin = env.OriginOf(root.Value());
    CHECK(env.OriginOf(extra.Value()) == ObjectOrigin::Runtime);
    String rootName(env.allocator);
    String extraName(env.allocator);
    REQUIRE(env.NameOf(root.Value(), rootName));
    REQUIRE(env.NameOf(extra.Value(), extraName));

    const ObjectHandle extraNew = RegenerateSlotComponent(env, extra.Value());
    REQUIRE(!extraNew.IsNull());
    const ObjectHandle rootNew = RegenerateSlotComponent(env, root.Value());
    REQUIRE(!rootNew.IsNull());
    String extraNewName(env.allocator);
    String rootNewName(env.allocator);
    REQUIRE(env.NameOf(extraNew, extraNewName));
    CHECK(extraNewName.View() == extraName.View());
    REQUIRE(env.NameOf(rootNew, rootNewName));
    CHECK(rootNewName.View() == rootName.View());
    CHECK(env.OriginOf(extraNew) == ObjectOrigin::Runtime);
    CHECK(env.OriginOf(rootNew) == rootOrigin);
    auto kept = world.GetComponentAnchor(rootNew);
    REQUIRE(kept);
    CHECK(kept.Value().translation == anchor.translation);
    auto keptFrame = world.GetComponentAnchorFrame(rootNew);
    REQUIRE(keptFrame);
    CHECK(!keptFrame.Value().identity);
    CHECK(keptFrame.Value().matrix == frame.Value().matrix);
    CHECK(keptFrame.Value().components.translation == frame.Value().components.translation);
    auto actorRoot = world.With<Actor>(actor.Value(),
                                       [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(actorRoot);
    CHECK(actorRoot.Value() == rootNew);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
}

// Actor 재생성(32.75절 c6a-D3): 새 Actor의 선언 root가 옛 root의 앵커·앵커 frame을 잇는다.
TEST(ActorRegeneration_ActorKeepsRootAnchor) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto actor = world.SpawnActor<world_fixture::SubobjectActor>();
    REQUIRE(actor);
    const auto partsOf = [&world](ObjectHandle owner, ObjectHandle* out) noexcept {
        return world
            .With<world_fixture::SubobjectActor>(
                owner,
                [out](world_fixture::SubobjectActor& value) noexcept {
                    out[0] = value.Root();
                    out[1] = value.Part();
                    out[2] = value.Logic();
                })
            .IsOk();
    };
    ObjectHandle oldParts[3];
    REQUIRE(partsOf(actor.Value(), oldParts));
    auto frame = MakeSlotAnchorFrame();
    REQUIRE(frame);
    Transform anchor;
    anchor.translation = Vec3d(0, 0, 250);
    REQUIRE(world.SetComponentAnchor(oldParts[0], anchor, frame.Value()));

    ActorRegenerationRecord record(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(actor.Value(), record));
    const ObjectHandle batch[] = {actor.Value()};
    REQUIRE(world.EndActorsForRegeneration(batch));
    auto made = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(made);
    ObjectHandle newParts[3];
    REQUIRE(partsOf(made.Value(), newParts));
    SlotRemapPairs pairs;
    pairs.Add(actor.Value(), made.Value());
    for (usize index = 0; index < 3; ++index) {
        pairs.Add(oldParts[index], newParts[index]);
    }

    REQUIRE(world.RestoreActorRegeneration(made.Value(), record, &SlotRemap, &pairs));
    REQUIRE(world.FinishSpawning(made.Value()));
    world.ReleaseRegenerationSlot(actor.Value());
    auto kept = world.GetComponentAnchor(newParts[0]);
    REQUIRE(kept);
    CHECK(kept.Value().translation == anchor.translation);
    auto keptFrame = world.GetComponentAnchorFrame(newParts[0]);
    REQUIRE(keptFrame);
    CHECK(!keptFrame.Value().identity);
    CHECK(keptFrame.Value().matrix == frame.Value().matrix);
    REQUIRE(world.Shutdown());
}

} // namespace world_actor_regeneration_slot_tests_file
