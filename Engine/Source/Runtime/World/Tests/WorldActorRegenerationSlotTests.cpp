#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/NFailAllocator.h>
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
// EI6c6a2·32.77절 EI6c6a3): 새 Actor가 옛 Actor의 목록·출처·Level 순서(편집 World)·외부 장부
// 칸·root 앵커를 잇고, 만들지 못한 Actor의 장부 칸은 자리를 놓을 때 한 번 release한다. 묶음이
// 겹쳐도 순서가 맞고, 새 component는 옛 이름·출처·앵커를 잇는다. World 할당이 어디서 실패해도 장부
// 칸이 한 곳에만 있고 자리가 남지 않는다.
using namespace rocks;
namespace world_actor_regeneration_slot_tests_file {

namespace {

constexpr uint32 MaxSlotActors = 8;
constexpr double SlotFrameSeconds = 1.0 / 60.0;
// 할당 실패 전수의 시도 상한이다(상한 안에서 실패가 닿지 않는 시도에 이른다).
constexpr uint64 MaxSlotAllocationAttempts = 4000;

// Error 로그 수다(조용한 정리·거짓 계약 위반이 없는지 — Manual LogSystem에 붙인다).
class SlotErrorCount final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level >= LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 시험 동안 Manual LogSystem을 설치하고 Error 수를 센다(World보다 먼저 만든다).
struct SlotLogs {
    SlotLogs() noexcept : logs(allocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    SlotErrorCount sink;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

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
        auto created = UniquePtr<World>::TryMake(allocator, failing, types, desc);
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
    // 영속 Level의 WorldSettings(Docs/Design/WorldSettings 2.4절 — 늘 0번)는 시험 Actor가 아니라
    // 뺀다.
    usize ListEntities(bool spawned, Guid* out) noexcept {
        usize count = 0;
        const ObjectHandle settings = world->LevelWorldSettings(world->PersistentLevel());
        auto read = world->With<Level>(world->PersistentLevel(), [&](Level& level) noexcept {
            const Span<const ObjectHandle> list = spawned ? level.SpawnedActors() : level.Actors();
            for (const ObjectHandle actor : list) {
                if (actor != settings && count < MaxSlotActors) {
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
    // World allocator다(할당 실패 전수가 켠다 — 꺼 두면 allocator 그대로).
    test::NFailAllocator failing{allocator};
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

// 할당 실패 시도 하나의 결과다: 실패한 단계(없으면 Done), 끝까지 만든 새 Actor, 실패가 닿았는지.
enum class SlotStep : uint32 {
    Capture,
    End,
    Spawn,
    Restore,
    Finish,
    Done
};

struct SlotAttempt {
    SlotStep step = SlotStep::Done;
    ObjectHandle fresh;
    bool reached = false;
};

// old를 World allocator의 attempt번째 할당 실패로 재생성한다(처리기 순서 — Capture → End → Spawn
// → Restore → Finish). Restore 실패면 처리기 Discard처럼 새 Actor를 재생성 끝내기로 버리고, 끝에
// 옛 Actor 자리를 놓고 한 프레임을 돈다. 실패한 단계의 오류는 OutOfMemory다.
SlotAttempt RegenerateSlotWithFailure(SlotWorld& env, ObjectHandle old, uint64 attempt) noexcept {
    World& world = *env.world;
    SlotAttempt out;
    ActorRegenerationRecord record(env.failing);
    const ObjectHandle batch[] = {old};
    env.failing.FailOnAttempt(attempt);
    out.step = SlotStep::Capture;
    Result<void> done = world.CaptureActorRegeneration(old, record);
    if (done) {
        out.step = SlotStep::End;
        done = world.EndActorsForRegeneration(batch);
    }

    if (done) {
        out.step = SlotStep::Spawn;
        auto spawned = world.SpawnActorForRegeneration(record.type, record);
        done = spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
        if (spawned) {
            out.fresh = spawned.Value();
        }
    }

    if (done) {
        out.step = SlotStep::Restore;
        SlotRemapPairs pairs;
        pairs.Add(old, out.fresh);
        done = world.RestoreActorRegeneration(out.fresh, record, &SlotRemap, &pairs);
        if (!done) {
            const ObjectHandle discarded[] = {out.fresh};
            CHECK(world.EndActorsForRegeneration(discarded));
            out.fresh = ObjectHandle{};
        }
    }

    if (done) {
        out.step = SlotStep::Finish;
        done = world.FinishSpawning(out.fresh);
        if (!done) {
            out.fresh = ObjectHandle{};
        }
    }

    out.reached = env.failing.Attempts() < attempt;
    env.failing.DisableFailure();
    if (done) {
        out.step = SlotStep::Done;
    } else {
        CHECK(done.Error() == ErrorCode::OutOfMemory);
    }

    world.ReleaseRegenerationSlot(old);
    CHECK(env.Frame());
    return out;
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

#if ROCKS_WITH_EDITOR_DATA
// 편집기가 잠시 보이는 Actor는 다시 만들어도 그 표시와 목록을 잇는다(RocksStrata 42.10절 6).
TEST(ActorRegeneration_EditWorldKeepsEditorPreview) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    SpawnParams params;
    params.editorPreview = true;
    auto shown = world.SpawnActor<Actor>(params);
    auto placed = world.SpawnActor<Actor>();
    REQUIRE(shown && placed);
    const Guid shownId = world.GetEntityId(shown.Value());
    const ObjectHandle olds[] = {shown.Value(), placed.Value()};
    const usize order[] = {0, 1};
    ObjectHandle fresh[2];
    REQUIRE(RegenerateSlotBatch(env, olds, order, fresh));
    CHECK(world.IsEditorPreviewActor(fresh[0]) && !world.IsEditorPreviewActor(fresh[1]));
    CHECK(world.FindActorByEntityId(shownId) == fresh[0]);
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(true, listed) == 1);
    CHECK(listed[0] == shownId);
    REQUIRE(world.Shutdown());
}
#endif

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

// 할당 실패 전수(32.77절 c6a3-D2): 편집 World 배치 Actor 셋의 가운데를 재생성하며 n번째 World
// 할당을 실패시킨다. 순서는 원래이거나(옛 Actor가 남음·새 Actor를 만듦) 가운데가 빠진 원래
// 순서다. 다음 재생성 끝내기와 Shutdown에 Error 로그가 없다(자리가 남지 않는다).
TEST(ActorRegeneration_EditWorldAllocationFailures) {
    bool reached = false;
    uint64 failed = 0;
    for (uint64 attempt = 1; !reached && attempt < MaxSlotAllocationAttempts; ++attempt) {
        SlotLogs logs;
        REQUIRE(logs.started);
        SlotWorld env(WorldKind::Editor);
        REQUIRE(env.Ready());
        World& world = *env.world;
        ObjectHandle actors[3];
        Guid ids[3];
        for (usize index = 0; index < 3; ++index) {
            auto spawned = world.SpawnActor<Actor>();
            REQUIRE(spawned);
            actors[index] = spawned.Value();
            ids[index] = world.GetEntityId(spawned.Value());
        }

        const SlotAttempt run = RegenerateSlotWithFailure(env, actors[1], attempt);
        reached = run.reached;
        failed += run.step != SlotStep::Done ? 1 : 0;
        const bool kept = run.step == SlotStep::Capture || run.step == SlotStep::End;
        const ObjectHandle middle = world.FindActorByEntityId(ids[1]);
        Guid listed[MaxSlotActors];
        if (kept || !run.fresh.IsNull()) {
            CHECK(middle == (kept ? actors[1] : run.fresh));
            REQUIRE(env.ListEntities(false, listed) == 3);
            for (usize index = 0; index < 3; ++index) {
                CHECK(listed[index] == ids[index]);
            }
        } else {
            CHECK(middle.IsNull());
            REQUIRE(env.ListEntities(false, listed) == 2);
            CHECK(listed[0] == ids[0]);
            CHECK(listed[1] == ids[2]);
        }

        // 남은 자리가 없으면 다음 재생성 끝내기도 Shutdown도 Error 로그가 없다.
        const ObjectHandle last[] = {actors[2]};
        const usize only[] = {0};
        ObjectHandle fresh[1];
        REQUIRE(RegenerateSlotBatch(env, last, only, fresh));
        REQUIRE(world.Shutdown());
        CHECK(logs.Errors() == 0);
    }

    CHECK(reached);
    CHECK(failed > 0);
}

// 할당 실패 전수(32.77절 c6a3-D2): 게임 World에서 장부 칸 묶음(5·9)으로 편입한 Actor 셋의 가운데를
// 재생성한다. 장부 칸은 한 곳에만 있다: End 전 실패면 옛 Actor가, 새 Actor를 만들면 새 Actor가 쥐고
// release가 없다. 그 밖은 release가 한 번이다(Spawn 실패는 옛 handle, 버림·생성 끝 실패는 새
// handle). Shutdown 뒤 release는 Actor마다 한 번이다(셋).
TEST(ActorRegeneration_LedgerAllocationFailures) {
    bool reached = false;
    uint64 released = 0;
    for (uint64 attempt = 1; !reached && attempt < MaxSlotAllocationAttempts; ++attempt) {
        SlotLogs logs;
        REQUIRE(logs.started);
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
        const Guid ids[] = {Guid{0xA110C, 1}, Guid{0xA110C, 2}, Guid{0xA110C, 3}};
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        REQUIRE(world.AdoptActors(held, options));
        REQUIRE(world.BeginPlay());

        const SlotAttempt run = RegenerateSlotWithFailure(env, adopted[1], attempt);
        reached = run.reached;
        const ObjectHandle middle = world.FindActorByEntityId(ids[1]);
        const bool holds = !middle.IsNull() && world.GetActorLedgerEntry(middle) == 5 &&
                           world.GetActorLedgerInstance(middle) == 9;
        if (run.step == SlotStep::Capture || run.step == SlotStep::End) {
            CHECK(middle == adopted[1]);
        } else if (run.step == SlotStep::Done) {
            CHECK(middle == run.fresh);
        } else {
            CHECK(middle.IsNull());
        }

        CHECK(log.count + (holds ? 1u : 0u) == 1);
        if (log.count == 1) {
            ++released;
            CHECK(log.entries[0] == 5);
            CHECK(log.instances[0] == 9);
            CHECK(run.step != SlotStep::Spawn || log.actors[0] == adopted[1]);
            CHECK(run.step == SlotStep::Spawn || log.actors[0] != adopted[1]);
        }

        const uint32 before = log.count;
        REQUIRE(world.Shutdown());
        CHECK(log.count == before + (holds ? 3u : 2u));
        CHECK(logs.Errors() == 0);
    }

    CHECK(reached);
    CHECK(released > 0);
}

// 버린 새 Actor(32.77절 c6a3-D1): Restore 뒤 새 Actor를 재생성 끝내기로 버리면 Error 로그 없이
// 레코드 삭제가 새 handle로 release를 한 번 하고, 자리는 빠진 자리로 돌아간다 — 같은 묶음의 뒤
// Actor가 원래 자리에 끼고, 옛 자리를 놓으면 표가 빈다(Shutdown에 Error가 없다).
TEST(ActorRegeneration_DiscardedActorReleasesOnce) {
    SlotLogs logs;
    REQUIRE(logs.started);
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    SlotLedgerLog log;
    REQUIRE(world.BindActorLedger(&SlotLedgerRelease, &log));
    RootRef<Object> held[1];
    REQUIRE(env.Build(1, ObjectOrigin::Default, held));
    const ObjectHandle tracked = held[0].Handle();
    ActorAdoptGroup group;
    group.actorCount = 1;
    group.ledgerEntry = 3;
    group.ledgerInstance = 4;
    const Guid trackedId[] = {Guid{0xD15C, 1u}};
    ActorAdoptOptions options;
    options.entityIds = trackedId;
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

    // 한 묶음: tracked(장부 칸)와 placed[0]·placed[1]. placed[0]을 만들었다 버리고 placed[1]을 뒤에
    // 만든다.
    const ObjectHandle olds[] = {tracked, placed[0], placed[1]};
    ActorRegenerationRecord records[3] = {ActorRegenerationRecord(env.allocator),
                                          ActorRegenerationRecord(env.allocator),
                                          ActorRegenerationRecord(env.allocator)};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(world.CaptureActorRegeneration(olds[index], records[index]));
    }

    REQUIRE(world.EndActorsForRegeneration(olds));
    auto trackedNew = world.SpawnActorForRegeneration(records[0].type, records[0]);
    auto firstNew = world.SpawnActorForRegeneration(records[1].type, records[1]);
    REQUIRE(trackedNew);
    REQUIRE(firstNew);
    CHECK(world.GetActorLedgerEntry(trackedNew.Value()) == 3);
    const ObjectHandle discard[] = {trackedNew.Value(), firstNew.Value()};
    REQUIRE(world.EndActorsForRegeneration(discard));
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == trackedNew.Value());
    CHECK(log.entries[0] == 3);
    CHECK(log.instances[0] == 4);
    auto secondNew = world.SpawnActorForRegeneration(records[2].type, records[2]);
    REQUIRE(secondNew);
    REQUIRE(world.FinishSpawning(secondNew.Value()));
    for (const ObjectHandle old : olds) {
        world.ReleaseRegenerationSlot(old);
    }

    CHECK(log.count == 1);
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 2);
    CHECK(listed[0] == ids[1]);
    CHECK(listed[1] == ids[2]);
    CHECK(env.ListEntities(true, listed) == 0);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
    CHECK(log.count == 1);
    CHECK(logs.Errors() == 0);
}

// 채운 뒤 잃은 새 Actor(32.77절 c6a3-D1 일반화 — c6a2 리뷰 nit 2): [X0,A1,B2,Y3,Z4]에서 앞 묶음이
// A1·Y3을 끝내고 A'을 채운 뒤 잃으면(레코드 삭제) 그 자리는 빠진 자리다. 다음 묶음이 B2를 끝내고
// Y'·B' 순서로 만들어도 [X,B,Y,Z]다(채움으로 남으면 B의 기준 번호와 Y의 끼울 번호가 어긋난다).
TEST(ActorRegeneration_LostFreshActorCountsAsMissing) {
    SlotLogs logs;
    REQUIRE(logs.started);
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

    ActorRegenerationRecord a(env.allocator);
    ActorRegenerationRecord y(env.allocator);
    const ObjectHandle firstBatch[] = {actors[1], actors[3]};
    REQUIRE(world.CaptureActorRegeneration(actors[1], a));
    REQUIRE(world.CaptureActorRegeneration(actors[3], y));
    REQUIRE(world.EndActorsForRegeneration(firstBatch));
    auto lost = world.SpawnActorForRegeneration(a.type, a);
    REQUIRE(lost);
    REQUIRE(world.FinishSpawning(lost.Value()));
    REQUIRE(world.DestroyActor(lost.Value()));
    REQUIRE(env.Frame());

    ActorRegenerationRecord b(env.allocator);
    const ObjectHandle secondBatch[] = {actors[2]};
    REQUIRE(world.CaptureActorRegeneration(actors[2], b));
    REQUIRE(world.EndActorsForRegeneration(secondBatch));
    auto yNew = world.SpawnActorForRegeneration(y.type, y);
    REQUIRE(yNew);
    auto bNew = world.SpawnActorForRegeneration(b.type, b);
    REQUIRE(bNew);
    REQUIRE(world.FinishSpawning(yNew.Value()));
    REQUIRE(world.FinishSpawning(bNew.Value()));
    world.ReleaseRegenerationSlot(actors[1]);
    world.ReleaseRegenerationSlot(actors[3]);
    world.ReleaseRegenerationSlot(actors[2]);
    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 4);
    CHECK(listed[0] == ids[0]);
    CHECK(listed[1] == ids[2]);
    CHECK(listed[2] == ids[3]);
    CHECK(listed[3] == ids[4]);
    REQUIRE(world.Shutdown());
    CHECK(logs.Errors() == 0);
}

// 버리기와 잃기가 섞인 묶음(32.78절 c6a4-D1·D3): [X0,A1,B2,C3,Y4]에서 A·B·C를 끝낸 뒤 A'은 만들어
// 버리고(재생성 끝내기 — 이어지는 할당이 모두 실패해도 버리기 묶음은 할당하지 않는다), B'은 끝까지
// 만든 뒤 잃고, C'을 만들면 [X,C,Y]다. 장부 release는 없고 Shutdown에 Error가 없다.
TEST(ActorRegeneration_DiscardAndLossKeepOrder) {
    SlotLogs logs;
    REQUIRE(logs.started);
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

    const ObjectHandle olds[] = {actors[1], actors[2], actors[3]};
    ActorRegenerationRecord records[3] = {ActorRegenerationRecord(env.allocator),
                                          ActorRegenerationRecord(env.allocator),
                                          ActorRegenerationRecord(env.allocator)};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(world.CaptureActorRegeneration(olds[index], records[index]));
    }

    REQUIRE(world.EndActorsForRegeneration(olds));
    auto a = world.SpawnActorForRegeneration(records[0].type, records[0]);
    REQUIRE(a);
    const ObjectHandle discard[] = {a.Value()};
    env.failing.FailFromAttempt(1);
    const Result<void> discarded = world.EndActorsForRegeneration(discard);
    env.failing.DisableFailure();
    REQUIRE(discarded);
    CHECK(world.FindActorByEntityId(ids[1]).IsNull());
    auto b = world.SpawnActorForRegeneration(records[1].type, records[1]);
    REQUIRE(b);
    REQUIRE(world.FinishSpawning(b.Value()));
    REQUIRE(world.DestroyActor(b.Value()));
    REQUIRE(env.Frame());
    auto c = world.SpawnActorForRegeneration(records[2].type, records[2]);
    REQUIRE(c);
    REQUIRE(world.FinishSpawning(c.Value()));
    for (const ObjectHandle old : olds) {
        world.ReleaseRegenerationSlot(old);
    }

    Guid listed[MaxSlotActors];
    REQUIRE(env.ListEntities(false, listed) == 3);
    CHECK(listed[0] == ids[0]);
    CHECK(listed[1] == ids[3]);
    CHECK(listed[2] == ids[4]);
    REQUIRE(world.Shutdown());
    CHECK(logs.Errors() == 0);
}

// 자리가 열린 채 그 자리를 채운 새 Actor를 다시 끝내기(32.79절 c6a4 리뷰 should 1): 생성을 끝낸
// A'은 버리기가 아니므로 앞 묶음이 놓지 않은 자리는 계약 위반이다(Error 하나 뒤 놓는다). 다시 만든
// A''이 장부 칸을 쥐고, 두 자리를 놓아도 release가 없으며 표가 빈다(Shutdown에 Error가 없다).
TEST(ActorRegeneration_RegenerateFreshWhileSlotOpen) {
    SlotLogs logs;
    REQUIRE(logs.started);
    SlotWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    SlotLedgerLog log;
    REQUIRE(world.BindActorLedger(&SlotLedgerRelease, &log));
    RootRef<Object> held[2];
    REQUIRE(env.Build(2, ObjectOrigin::Default, held));
    const ObjectHandle adopted[] = {held[0].Handle(), held[1].Handle()};
    ActorAdoptGroup group;
    group.actorCount = 2;
    group.ledgerEntry = 5;
    group.ledgerInstance = 9;
    const Guid ids[] = {Guid{0x1EE, 1}, Guid{0x1EE, 2}};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    REQUIRE(world.AdoptActors(held, options));
    REQUIRE(world.BeginPlay());

    // 앞 묶음: A를 끝내고 A'을 끝까지 만들지만 자리를 놓지 않는다.
    ActorRegenerationRecord first(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(adopted[1], first));
    const ObjectHandle olds[] = {adopted[1]};
    REQUIRE(world.EndActorsForRegeneration(olds));
    auto fresh = world.SpawnActorForRegeneration(first.type, first);
    REQUIRE(fresh);
    REQUIRE(world.FinishSpawning(fresh.Value()));
    REQUIRE(logs.Errors() == 0);

    // 뒤 묶음: A'을 다시 끝낸다.
    ActorRegenerationRecord second(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(fresh.Value(), second));
    const ObjectHandle again[] = {fresh.Value()};
    REQUIRE(world.EndActorsForRegeneration(again));
    CHECK(logs.Errors() == 1);
    auto last = world.SpawnActorForRegeneration(second.type, second);
    REQUIRE(last);
    REQUIRE(world.FinishSpawning(last.Value()));
    CHECK(world.GetActorLedgerEntry(last.Value()) == 5);
    CHECK(world.GetActorLedgerInstance(last.Value()) == 9);
    CHECK(world.FindActorByEntityId(ids[1]) == last.Value());
    world.ReleaseRegenerationSlot(fresh.Value());
    world.ReleaseRegenerationSlot(adopted[1]);
    REQUIRE(env.Frame());
    CHECK(log.count == 0);
    REQUIRE(world.Shutdown());
    CHECK(logs.Errors() == 1);
    CHECK(log.count == 2);
}

// 이름이 정체인 출처(32.77절 c6a3-D5 — c6a2 리뷰 should 1): 선언 subobject의 옛 이름을 다른 객체가
// 쥐면 새 이름으로 만들지 않고 AlreadyExists다(Error 로그). Default 출처는 Warning 뒤 새 이름이다.
TEST(ActorRegeneration_IdentityNameNotReplaced) {
    SlotLogs logs;
    REQUIRE(logs.started);
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto actor = world.SpawnActor<world_fixture::SubobjectActor>();
    REQUIRE(actor);
    ObjectHandle part;
    ObjectHandle logic;
    REQUIRE(world.With<world_fixture::SubobjectActor>(
        actor.Value(), [&](world_fixture::SubobjectActor& value) noexcept {
            part = value.Part();
            logic = value.Logic();
        }));
    ComponentRegenerationRecord record(env.allocator);
    REQUIRE(world.CaptureComponentRegeneration(part, record));
    CHECK(record.origin == ObjectOrigin::ClassSubobject);
    const ObjectHandle batch[] = {part};
    REQUIRE(world.EndComponentsForRegeneration(batch));
    // 옛 이름이 놓이지 않은 상황(이름 놓기 실패)을 다른 객체의 이름으로 만든다.
    record.name.Clear();
    REQUIRE(env.NameOf(logic, record.name));
    CHECK(world.AddComponentForRegeneration(actor.Value(), record.type, record).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(logs.Errors() == 1);

    record.origin = ObjectOrigin::Default;
    auto renamed = world.AddComponentForRegeneration(actor.Value(), record.type, record);
    REQUIRE(renamed);
    String name(env.allocator);
    REQUIRE(env.NameOf(renamed.Value(), name));
    CHECK(name.View() != record.name.View());
    CHECK(env.OriginOf(renamed.Value()) == ObjectOrigin::Default);
    REQUIRE(world.FinishComponentRegeneration(renamed.Value()));
    REQUIRE(world.Shutdown());
    CHECK(logs.Errors() == 1);
}

// 새 revision이 root 아닌 부분을 잃으면(짝이 없다) 그것에 붙어 있던 다른 Actor와 더한 component가
// 월드 자리를 지키며 새 root에 붙는다. 더한 component 때문에 Actor 재생성이 실패하지 않는다(Docs/
// Design/Prefab/39-VanishedSubobjects.ko.md 16.46.5절).
TEST(ActorRegeneration_LostParentKeepsWorldPlace) {
    SlotWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto actor = world.SpawnActor<world_fixture::SubobjectActor>();
    auto rider = world.SpawnActor<Actor>();
    REQUIRE(actor && rider);
    auto seat = world.AddComponent<SceneComponent>(rider.Value());
    auto extra = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(seat && extra);
    REQUIRE(world.With<Actor>(rider.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(seat.Value());
    }));
    ObjectHandle part;
    REQUIRE(world.With<world_fixture::SubobjectActor>(
        actor.Value(),
        [&](world_fixture::SubobjectActor& value) noexcept { part = value.Part(); }));
    const auto rootOf = [&world](ObjectHandle owner) noexcept {
        auto root =
            world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };
    const auto put = [&world](ObjectHandle component, const Vec3d& location, double scale,
                              ObjectHandle parent) noexcept {
        Transform relative;
        relative.translation = location;
        relative.scale = Vec3d(scale, scale, scale);
        auto placed = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(relative).IsOk() &&
                   (parent.IsNull() || scene.AttachTo(parent).IsOk());
        });
        return placed && placed.Value();
    };
    const auto placeOf = [&world](ObjectHandle component) noexcept {
        Transform out;
        (void)world.With<SceneComponent>(component, [&out](SceneComponent& scene) noexcept {
            out = scene.WorldTransformOrComponents();
        });
        return out;
    };
    // 2의 거듭제곱 크기라 값이 정확하다.
    REQUIRE(put(rootOf(actor.Value()), Vec3d(100.0, 0.0, 0.0), 2.0, {}));
    REQUIRE(put(part, Vec3d(0.0, 50.0, 0.0), 4.0, {}));
    REQUIRE(put(seat.Value(), Vec3d(1.0, 2.0, 3.0), 1.0, part));
    REQUIRE(put(extra.Value(), Vec3d(-3.0, 0.0, 5.0), 0.5, part));
    const Transform seatPlace = placeOf(seat.Value());
    const Transform extraPlace = placeOf(extra.Value());

    ActorRegenerationRecord record(env.allocator);
    ComponentRegenerationRecord extraRecord(env.allocator);
    REQUIRE(world.CaptureActorRegeneration(actor.Value(), record));
    REQUIRE(world.CaptureComponentRegeneration(extra.Value(), extraRecord));
    const ObjectHandle batch[] = {actor.Value()};
    REQUIRE(world.EndActorsForRegeneration(batch));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    auto freshExtra =
        world.AddComponentForRegeneration(fresh.Value(), extraRecord.type, extraRecord);
    REQUIRE(freshExtra);
    // part의 짝은 넣지 않는다.
    SlotRemapPairs pairs;
    pairs.Add(actor.Value(), fresh.Value());
    pairs.Add(extra.Value(), freshExtra.Value());
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &SlotRemap, &pairs));
    REQUIRE(
        world.RestoreComponentRegeneration(freshExtra.Value(), extraRecord, &SlotRemap, &pairs));
    REQUIRE(world.FinishSpawning(fresh.Value()));
    world.ReleaseRegenerationSlot(actor.Value());

    const ObjectHandle newRoot = rootOf(fresh.Value());
    for (const ObjectHandle child : {seat.Value(), freshExtra.Value()}) {
        auto parent = world.With<SceneComponent>(
            child, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        REQUIRE(parent);
        CHECK(parent.Value() == newRoot);
    }

    CHECK(placeOf(seat.Value()).translation == seatPlace.translation);
    CHECK(placeOf(seat.Value()).scale == seatPlace.scale);
    CHECK(placeOf(freshExtra.Value()).translation == extraPlace.translation);
    CHECK(placeOf(freshExtra.Value()).scale == extraPlace.scale);
    REQUIRE(world.Shutdown());
}

} // namespace world_actor_regeneration_slot_tests_file
