#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Actor Level 목록 옮기기 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.3절): 실행 중
// 생성 목록과 영속 목록 사이를 순서·위치·장부 칸을 지켜 옮기고, 잘못된 입력은 아무것도 바꾸지
// 않고 거부한다.
namespace world_actor_list_tests_file {

using rocks::ActorAdoptGroup;
using rocks::ActorAdoptList;
using rocks::ActorAdoptOptions;
using rocks::ActorState;
using rocks::Array;
using rocks::ErrorCode;
using rocks::Guid;
using rocks::Level;
using rocks::ModuleRegistration;
using rocks::ObjectHandle;
using rocks::ObjectLifecycle;
using rocks::ObjectSlotHold;
using rocks::Result;
using rocks::RootRef;
using rocks::Span;
using rocks::SystemAllocator;
using rocks::TypeRegistry;
using rocks::uint32;
using rocks::uint64;
using rocks::UniquePtr;
using rocks::usize;
using rocks::World;
using rocks::WorldDesc;
using rocks::WorldKind;
using rocks::WorldSubsystem;
using rocks::WorldSubsystemType;
using rocks::world_fixture::SubobjectActor;

namespace {

constexpr uint32 MaxListActors = 4;
constexpr uint32 MaxListNodes = 64;
// 시험 장부 칸이다.
constexpr uint32 ListLedgerEntry = 5;
constexpr uint32 ListLedgerInstance = 9;

struct ListLedgerLog {
    ObjectHandle actors[8];
    uint32 entries[8] = {};
    uint32 instances[8] = {};
    uint32 count = 0;
};

void OnListLedgerRelease(ObjectHandle actor, uint32 entry, uint32 instance, void* user) noexcept {
    auto* log = static_cast<ListLedgerLog*>(user);
    if (log->count < 8) {
        log->actors[log->count] = actor;
        log->entries[log->count] = entry;
        log->instances[log->count] = instance;
        ++log->count;
    }
}

// Subsystem Initialize(hook 깊이) 안 옮기기·장부 칸 바꾸기 결과다.
ErrorCode hookMoveError = ErrorCode::None;
ErrorCode hookRetagError = ErrorCode::None;

class ListMoveSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        auto spawned = world.SpawnActor<SubobjectActor>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        const ObjectHandle actors[] = {spawned.Value()};
        auto moved = world.MoveActorsToList(actors, ActorAdoptList::Spawned);
        hookMoveError = moved ? ErrorCode::None : moved.Error();
        const rocks::ActorLedgerRetag retag[] = {{spawned.Value(), 1, 1}};
        auto retagged = world.RetagActorLedgers(retag);
        hookRetagError = retagged ? ErrorCode::None : retagged.Error();
        return Result<void>::Success();
    }
};

struct ListWorld {
    explicit ListWorld(uint64 context, WorldKind kind = WorldKind::Editor,
                       Span<const WorldSubsystemType> subsystems = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = rocks::RegisterWorldTypes(modules).IsOk() &&
                     rocks::generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "ActorList";
        desc.context = {0x4c495354ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = subsystems;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = rocks::Move(created.Value());
        }
    }

    ~ListWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    // SubobjectActor count개를 바깥 생성 허가로 만들어 level의 Spawned 목록에 편입한다(장부 칸
    // entry·instance — 0이면 칸 없음).
    bool Adopt(usize count, ObjectHandle* out, const Guid* ids, ObjectHandle level = {},
               uint32 entry = 0, uint32 instance = 0) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit || count > MaxListActors) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        ObjectHandle roots[MaxListActors];
        for (usize index = 0; index < count; ++index) {
            auto actor =
                context.Value()->Create<rocks::Actor>(rocks::ObjectTypeIdOf<SubobjectActor>());
            if (!actor) {
                return false;
            }

            roots[index] = actor.Value();
            ObjectHandle subobjects[MaxListNodes];
            if (!context.Value()->CreateDeclaredSubobjects(
                    actor.Value(), Span<ObjectHandle>(subobjects, MaxListNodes))) {
                return false;
            }
        }

        RootRef<rocks::Object> held[MaxListActors];
        if (!context.Value()
                 ->Commit(Span<const ObjectHandle>(roots, count),
                          Span<RootRef<rocks::Object>>(held, count))
                 .IsOk()) {
            return false;
        }

        ActorAdoptGroup group;
        group.actorCount = static_cast<uint32>(count);
        group.ledgerEntry = entry;
        group.ledgerInstance = instance;
        ActorAdoptOptions options;
        options.entityIds = Span<const Guid>(ids, count);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.level = level;
        if (!world->AdoptActors(Span<RootRef<rocks::Object>>(held, count), options)) {
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            out[index] = roots[index];
        }

        return true;
    }

    // level의 영속 목록(placed)과 실행 중 생성 목록(spawned)이 기대와 같은지 본다.
    // placed는 영속 목록의 0번 WorldSettings(그 Level에 있으면) 뒤 순서다.
    bool ListsAre(ObjectHandle level, Span<const ObjectHandle> placed,
                  Span<const ObjectHandle> spawned) noexcept {
        const ObjectHandle settings = world->LevelWorldSettings(level);
        const usize skip = settings.IsNull() ? 0 : 1;
        auto same = world->With<Level>(level, [&](Level& value) noexcept {
            if (value.Actors().Size() != skip + placed.Size() ||
                value.SpawnedActors().Size() != spawned.Size() ||
                (skip != 0 && value.Actors()[0] != settings)) {
                return false;
            }

            for (usize index = 0; index < placed.Size(); ++index) {
                if (value.Actors()[skip + index] != placed[index]) {
                    return false;
                }
            }

            for (usize index = 0; index < spawned.Size(); ++index) {
                if (value.SpawnedActors()[index] != spawned[index]) {
                    return false;
                }
            }

            return true;
        });
        return same && same.Value();
    }

    bool Frame() noexcept {
        return world->Tick(1.0 / 60.0).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

ErrorCode MoveError(World& world, Span<const ObjectHandle> actors, ActorAdoptList list,
                    uint32 entry = 0, uint32 instance = 0) noexcept {
    auto moved = world.MoveActorsToList(actors, list, entry, instance);
    return moved ? ErrorCode::None : moved.Error();
}

} // namespace

// 영속 목록으로 옮기면 그 끝에 순서대로 붙고 실행 중 생성 목록에서는 순서를 지켜 빠지며 장부 칸이
// 비고 통지가 없다. 되돌리면 실행 중 생성 목록 끝에 장부 칸과 함께 붙는다. 옮긴 뒤 위치가 맞아야
// 파괴의 목록 떼기가 맞는 원소를 뗀다.
TEST(World_MoveActorsToListPlacedAndBack) {
    ListWorld env(1);
    REQUIRE(env.Ready());
    World& world = *env.world;
    ListLedgerLog log;
    REQUIRE(world.BindActorLedger(&OnListLedgerRelease, &log));
    const ObjectHandle level = world.PersistentLevel();
    auto direct = world.SpawnActor<SubobjectActor>();
    REQUIRE(direct);
    ObjectHandle adopted[3];
    const Guid ids[] = {Guid{0x4c31, 1}, Guid{0x4c31, 2}, Guid{0x4c31, 3}};
    REQUIRE(env.Adopt(3, adopted, ids, {}, ListLedgerEntry, ListLedgerInstance));
    const ObjectHandle a = adopted[0];
    const ObjectHandle b = adopted[1];
    const ObjectHandle c = adopted[2];
    {
        const ObjectHandle placed[] = {direct.Value()};
        CHECK(env.ListsAre(level, placed, adopted));
    }

    // 뒤 위치부터 넘겨도 목록 순서는 넘긴 순서다.
    const ObjectHandle moved[] = {c, a};
    REQUIRE(world.MoveActorsToList(moved, ActorAdoptList::Placed));
    {
        const ObjectHandle placed[] = {direct.Value(), c, a};
        const ObjectHandle spawned[] = {b};
        CHECK(env.ListsAre(level, placed, spawned));
    }

    CHECK(world.GetActorLedgerEntry(a) == 0);
    CHECK(world.GetActorLedgerInstance(c) == 0);
    CHECK(world.GetActorLedgerEntry(b) == ListLedgerEntry);
    CHECK(log.count == 0);
    CHECK(world.GetActorLevel(a).Value() == level);
    CHECK(world.FindActorByEntityId(ids[0]) == a);

    REQUIRE(world.MoveActorsToList(moved, ActorAdoptList::Spawned, ListLedgerEntry,
                                   ListLedgerInstance));
    {
        const ObjectHandle placed[] = {direct.Value()};
        const ObjectHandle spawned[] = {b, c, a};
        CHECK(env.ListsAre(level, placed, spawned));
    }

    CHECK(world.GetActorLedgerEntry(a) == ListLedgerEntry);
    CHECK(world.GetActorLedgerInstance(c) == ListLedgerInstance);
    CHECK(log.count == 0);

    // 위치가 맞으면 가운데 c를 떼도 남은 순서가 맞고 장부 통지는 c다.
    REQUIRE(world.DestroyActor(c));
    REQUIRE(env.Frame());
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == c && log.entries[0] == ListLedgerEntry &&
          log.instances[0] == ListLedgerInstance);
    {
        const ObjectHandle placed[] = {direct.Value()};
        CHECK(world
                  .With<Level>(
                      level,
                      [&](Level& value) noexcept {
                          return value.SpawnedActors().Size() == 2 &&
                                 (value.SpawnedActors()[0] == b || value.SpawnedActors()[1] == b) &&
                                 (value.SpawnedActors()[0] == a || value.SpawnedActors()[1] == a);
                      })
                  .Value());
        CHECK(world
                  .With<Level>(level,
                               [&](Level& value) noexcept {
                                   return value.Actors().Size() == 2 &&
                                          value.Actors()[1] == placed[0];
                               })
                  .Value());
    }

    // 영속 목록 가운데 원소를 옮긴 뒤에도 남은 영속 Actor의 위치가 맞다(순서를 지켜 뗀다).
    const ObjectHandle first[] = {a};
    REQUIRE(world.MoveActorsToList(first, ActorAdoptList::Placed));
    auto tail = world.SpawnActor<SubobjectActor>();
    REQUIRE(tail);
    REQUIRE(world.MoveActorsToList(first, ActorAdoptList::Spawned, ListLedgerEntry,
                                   ListLedgerInstance));
    REQUIRE(world.DestroyActor(direct.Value()));
    REQUIRE(env.Frame());
    {
        const ObjectHandle placed[] = {tail.Value()};
        CHECK(world
                  .With<Level>(level,
                               [&](Level& value) noexcept {
                                   return value.Actors().Size() == 2 &&
                                          value.Actors()[1] == placed[0];
                               })
                  .Value());
    }

    REQUIRE(world.Shutdown());
}

// 잘못된 입력은 모두 실패이고 목록·장부 칸이 그대로다.
TEST(World_MoveActorsToListRejects) {
    {
        ListWorld game(2, WorldKind::Game);
        REQUIRE(game.Ready());
        auto actor = game.world->SpawnActor<SubobjectActor>();
        REQUIRE(actor);
        const ObjectHandle actors[] = {actor.Value()};
        CHECK(MoveError(*game.world, actors, ActorAdoptList::Placed) == ErrorCode::Unsupported);
        REQUIRE(game.world->Shutdown());
    }

    {
        hookMoveError = ErrorCode::None;
        hookRetagError = ErrorCode::None;
        const WorldSubsystemType subsystems[] = {
            rocks::MakeSubsystemType<WorldSubsystem, ListMoveSubsystem>("ListMove")};
        ListWorld hooked(3, WorldKind::Editor, subsystems);
        REQUIRE(hooked.Ready());
        CHECK(hookMoveError == ErrorCode::Busy);
        CHECK(hookRetagError == ErrorCode::Busy);
        REQUIRE(hooked.world->Shutdown());
    }

    ListWorld env(4);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    auto other = world.CreateLevel("Other");
    REQUIRE(other);
    auto placedActor = world.SpawnActor<SubobjectActor>();
    REQUIRE(placedActor);
    ObjectHandle spawned[2];
    const Guid ids[] = {Guid{0x4c32, 1}, Guid{0x4c32, 2}};
    REQUIRE(env.Adopt(2, spawned, ids));
    ObjectHandle foreign[1];
    const Guid foreignIds[] = {Guid{0x4c32, 3}};
    REQUIRE(env.Adopt(1, foreign, foreignIds, other.Value()));
    const ObjectHandle placed[] = {placedActor.Value()};
    auto unchanged = [&]() noexcept {
        const ObjectHandle foreignSpawned[] = {foreign[0]};
        return env.ListsAre(level, placed, spawned) &&
               env.ListsAre(other.Value(), {}, foreignSpawned);
    };

    // 장부를 묶지 않았는데 장부 칸을 주면 거부한다.
    const ObjectHandle one[] = {spawned[0]};
    const ObjectHandle onePlaced[] = {placed[0]};
    CHECK(MoveError(world, onePlaced, ActorAdoptList::Spawned, ListLedgerEntry) ==
          ErrorCode::InvalidArgument);
    ListLedgerLog log;
    REQUIRE(world.BindActorLedger(&OnListLedgerRelease, &log));

    CHECK(MoveError(world, {}, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
    // Placed인데 장부 칸, ledgerInstance만.
    CHECK(MoveError(world, one, ActorAdoptList::Placed, ListLedgerEntry) ==
          ErrorCode::InvalidArgument);
    CHECK(MoveError(world, onePlaced, ActorAdoptList::Spawned, 0, ListLedgerInstance) ==
          ErrorCode::InvalidArgument);
    // 이미 그 목록.
    CHECK(MoveError(world, one, ActorAdoptList::Spawned) == ErrorCode::InvalidArgument);
    CHECK(MoveError(world, onePlaced, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
    // 중복.
    const ObjectHandle twice[] = {spawned[0], spawned[1], spawned[0]};
    CHECK(MoveError(world, twice, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
    // Level 섞임.
    const ObjectHandle mixed[] = {spawned[0], foreign[0]};
    CHECK(MoveError(world, mixed, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
    // 목록 섞임(한쪽은 이미 영속 목록).
    const ObjectHandle lists[] = {spawned[0], placed[0]};
    CHECK(MoveError(world, lists, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
    // 기록 없는 handle.
    const ObjectHandle stale[] = {spawned[0], ObjectHandle{}};
    CHECK(MoveError(world, stale, ActorAdoptList::Placed) == ErrorCode::StaleHandle);
    CHECK(unchanged());

    // 파괴 대기.
    REQUIRE(world.DestroyActor(spawned[1]));
    const ObjectHandle doomed[] = {spawned[0], spawned[1]};
    CHECK(MoveError(world, doomed, ActorAdoptList::Placed) == ErrorCode::Destroyed);
    CHECK(unchanged());
    CHECK(world.GetActorState(spawned[0]).Value() == ActorState::Initialized);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
    // 종료 이후.
    CHECK(MoveError(world, one, ActorAdoptList::Placed) == ErrorCode::ShuttingDown);

    // Initialize 전(Created).
    ListWorld created(5);
    REQUIRE(created.registered && created.world.Get() != nullptr);
    CHECK(MoveError(*created.world, one, ActorAdoptList::Placed) == ErrorCode::InvalidArgument);
}

// 장부 칸 바꾸기(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O5): 실행 중 생성 Actor의 칸
// 둘만 바뀌고 목록·순서·Entity·통지는 그대로다. 정리 통지는 새 칸으로 온다. 잘못된 입력은
// 아무것도 바꾸지 않는다(새 칸 0·장부 칸 없는 Actor·영속 목록 Actor·중복·파괴 대기·기록 없음,
// 빈 입력, 장부 없음, Game World, hook 안 Busy는 World_MoveActorsToListRejects, Initialize 전,
// 종료 이후). 실패 뒤 같은 Actor의 바꾸기가 다시 된다(중복 표지가 남지 않는다).
TEST(World_RetagActorLedgers) {
    {
        ListWorld game(6, WorldKind::Game);
        REQUIRE(game.Ready());
        auto actor = game.world->SpawnActor<SubobjectActor>();
        REQUIRE(actor);
        const rocks::ActorLedgerRetag retag[] = {{actor.Value(), 1, 1}};
        CHECK(game.world->RetagActorLedgers(retag).Error() == ErrorCode::Unsupported);
        REQUIRE(game.world->Shutdown());
    }

    ListWorld env(7);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    ObjectHandle adopted[3];
    const Guid ids[] = {Guid{0x5254, 1}, Guid{0x5254, 2}, Guid{0x5254, 3}};
    {
        // 장부를 묶기 전에는 장부 칸이 있는 바꾸기를 받지 않는다.
        auto loose = world.SpawnActor<SubobjectActor>();
        REQUIRE(loose);
        const rocks::ActorLedgerRetag retag[] = {{loose.Value(), 1, 1}};
        CHECK(world.RetagActorLedgers(retag).Error() == ErrorCode::InvalidArgument);
        REQUIRE(world.DestroyActor(loose.Value()));
        REQUIRE(env.Frame());
    }

    ListLedgerLog log;
    REQUIRE(world.BindActorLedger(&OnListLedgerRelease, &log));
    REQUIRE(env.Adopt(3, adopted, ids, {}, ListLedgerEntry, ListLedgerInstance));
    auto placedActor = world.SpawnActor<SubobjectActor>();
    REQUIRE(placedActor);
    ObjectHandle plain[1];
    const Guid plainId[] = {Guid{0x5254, 4}};
    REQUIRE(env.Adopt(1, plain, plainId));
    constexpr uint32 NextEntry = 11;
    constexpr uint32 NextInstance = 13;

    auto unchanged = [&]() noexcept {
        for (const ObjectHandle actor : adopted) {
            if (world.GetActorLedgerEntry(actor) != ListLedgerEntry ||
                world.GetActorLedgerInstance(actor) != ListLedgerInstance) {
                return false;
            }
        }

        return true;
    };
    auto retagError = [&](Span<const rocks::ActorLedgerRetag> retags) noexcept {
        auto retagged = world.RetagActorLedgers(retags);
        return retagged ? ErrorCode::None : retagged.Error();
    };
    CHECK(retagError({}) == ErrorCode::InvalidArgument);
    const rocks::ActorLedgerRetag zero[] = {{adopted[0], 0, NextInstance}};
    CHECK(retagError(zero) == ErrorCode::InvalidArgument);
    const rocks::ActorLedgerRetag untracked[] = {{adopted[0], NextEntry, NextInstance},
                                                 {plain[0], NextEntry, NextInstance}};
    CHECK(retagError(untracked) == ErrorCode::InvalidArgument);
    const rocks::ActorLedgerRetag persistent[] = {{adopted[0], NextEntry, NextInstance},
                                                  {placedActor.Value(), NextEntry, NextInstance}};
    CHECK(retagError(persistent) == ErrorCode::InvalidArgument);
    const rocks::ActorLedgerRetag twice[] = {{adopted[0], NextEntry, NextInstance},
                                             {adopted[0], NextEntry, NextInstance}};
    CHECK(retagError(twice) == ErrorCode::InvalidArgument);
    const rocks::ActorLedgerRetag stale[] = {{adopted[0], NextEntry, NextInstance},
                                             {ObjectHandle{}, NextEntry, NextInstance}};
    CHECK(retagError(stale) == ErrorCode::StaleHandle);
    // 뒤 원소가 실패해도 앞 원소의 중복 표지가 남지 않는다(같은 Actor 한 번은 된다).
    const rocks::ActorLedgerRetag same[] = {{adopted[0], ListLedgerEntry, ListLedgerInstance}};
    CHECK(retagError(same) == ErrorCode::None);
    CHECK(unchanged());

    // 둘만 바꾼다: 목록·순서·Entity는 그대로, 통지 없음.
    const rocks::ActorLedgerRetag retags[] = {{adopted[2], NextEntry, NextInstance},
                                              {adopted[0], NextEntry, 0}};
    REQUIRE(world.RetagActorLedgers(retags));
    CHECK(world.GetActorLedgerEntry(adopted[2]) == NextEntry);
    CHECK(world.GetActorLedgerInstance(adopted[2]) == NextInstance);
    CHECK(world.GetActorLedgerEntry(adopted[0]) == NextEntry);
    CHECK(world.GetActorLedgerInstance(adopted[0]) == 0);
    CHECK(world.GetActorLedgerEntry(adopted[1]) == ListLedgerEntry);
    CHECK(log.count == 0);
    CHECK(world.FindActorByEntityId(ids[2]) == adopted[2]);
    {
        const ObjectHandle placed[] = {placedActor.Value()};
        const ObjectHandle spawned[] = {adopted[0], adopted[1], adopted[2], plain[0]};
        CHECK(env.ListsAre(level, placed, spawned));
    }

    // 정리 통지는 새 칸으로 온다.
    REQUIRE(world.DestroyActor(adopted[2]));
    REQUIRE(env.Frame());
    REQUIRE(log.count == 1);
    CHECK(log.actors[0] == adopted[2] && log.entries[0] == NextEntry &&
          log.instances[0] == NextInstance);

    // 파괴 대기는 Destroyed이고 바꾸지 않는다.
    REQUIRE(world.DestroyActor(adopted[1]));
    const rocks::ActorLedgerRetag doomed[] = {{adopted[0], ListLedgerEntry, ListLedgerInstance},
                                              {adopted[1], NextEntry, NextInstance}};
    CHECK(retagError(doomed) == ErrorCode::Destroyed);
    CHECK(world.GetActorLedgerEntry(adopted[0]) == NextEntry);
    REQUIRE(env.Frame());
    REQUIRE(world.Shutdown());
    // 종료 이후.
    const rocks::ActorLedgerRetag late[] = {{adopted[0], NextEntry, NextInstance}};
    CHECK(retagError(late) == ErrorCode::ShuttingDown);

    // Initialize 전(Created).
    ListWorld created(8);
    REQUIRE(created.registered && created.world.Get() != nullptr);
    CHECK(created.world->RetagActorLedgers(late).Error() == ErrorCode::InvalidArgument);
}

// 장부 칸이 있는 Actor 묶음을 한 번에 없앤다: hold 하나가 모두를 잡고, 장부 통지가 없고, 다른
// Actor와 목록은 그대로다. 같은 hold로 handle이 보존된다.
TEST(World_DestroyActorsHoldsTheWholeGroup) {
    ListWorld env(9);
    REQUIRE(env.Ready());
    World& world = *env.world;
    ListLedgerLog log;
    REQUIRE(world.BindActorLedger(&OnListLedgerRelease, &log));
    const ObjectHandle level = world.PersistentLevel();
    ObjectHandle adopted[3];
    const Guid ids[] = {Guid{0x4c39, 1}, Guid{0x4c39, 2}, Guid{0x4c39, 3}};
    REQUIRE(env.Adopt(3, adopted, ids, {}, ListLedgerEntry, ListLedgerInstance));

    Array<ObjectHandle> nodes(env.allocator);
    REQUIRE(world.CollectSubtree(adopted[2], nodes));
    REQUIRE(world.CollectSubtree(adopted[0], nodes));
    const ObjectHandle doomed[] = {adopted[2], adopted[0]};
    ObjectSlotHold hold;
    REQUIRE(world.DestroyActors(doomed, hold));
    CHECK(hold.Size() == nodes.Size());
    CHECK(world.GetActorState(adopted[0]).Value() == ActorState::PendingDestroy);
    CHECK(world.GetActorState(adopted[2]).Value() == ActorState::PendingDestroy);
    CHECK(world.GetActorLedgerEntry(adopted[0]) == 0);
    // Entity ID는 요청할 때 놓는다(되살리기가 같은 ID를 쓴다).
    CHECK(world.FindActorByEntityId(ids[0]).IsNull());
    CHECK(world.FindActorByEntityId(ids[1]) == adopted[1]);

    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(log.count == 0);
    for (const ObjectHandle node : nodes) {
        auto state = world.Objects().InspectLifecycle(world.Access(), node);
        CHECK(state && state.Value() == ObjectLifecycle::Retired);
    }

    CHECK(world.Objects().Stats().heldSlots == nodes.Size());
    const ObjectHandle left[] = {adopted[1]};
    CHECK(env.ListsAre(level, {}, left));
    CHECK(world.GetActorLedgerEntry(adopted[1]) == ListLedgerEntry);

    hold.Release();
    CHECK(world.Objects().Stats().heldSlots == 0);
    REQUIRE(world.Shutdown());
}

// 하나라도 없앨 수 없으면 하나도 없애지 않는다.
TEST(World_DestroyActorsIsAllOrNothing) {
    ListWorld env(10);
    REQUIRE(env.Ready());
    World& world = *env.world;
    ListLedgerLog log;
    REQUIRE(world.BindActorLedger(&OnListLedgerRelease, &log));
    const ObjectHandle level = world.PersistentLevel();
    ObjectHandle adopted[2];
    const Guid ids[] = {Guid{0x4c3a, 1}, Guid{0x4c3a, 2}};
    REQUIRE(env.Adopt(2, adopted, ids, {}, ListLedgerEntry, ListLedgerInstance));
    auto gone = world.SpawnActor<SubobjectActor>();
    REQUIRE(gone);
    REQUIRE(world.DestroyActor(gone.Value()));

    ObjectSlotHold hold;
    const auto error = [&](Span<const ObjectHandle> actors) noexcept {
        auto destroyed = world.DestroyActors(actors, hold);
        return destroyed ? ErrorCode::None : destroyed.Error();
    };
    const auto unchanged = [&]() noexcept {
        return hold.IsEmpty() &&
               env.ListsAre(level, Span<const ObjectHandle>(&gone.Value(), 1), adopted) &&
               world.GetActorState(adopted[0]).Value() != ActorState::PendingDestroy &&
               world.GetActorLedgerInstance(adopted[0]) == ListLedgerInstance &&
               world.FindActorByEntityId(ids[0]) == adopted[0];
    };

    CHECK(error({}) == ErrorCode::InvalidArgument);
    const ObjectHandle stale[] = {adopted[0], ObjectHandle{}};
    CHECK(error(stale) == ErrorCode::StaleHandle);
    CHECK(unchanged());
    const ObjectHandle pending[] = {adopted[0], gone.Value()};
    CHECK(error(pending) == ErrorCode::InvalidArgument);
    CHECK(unchanged());
    const ObjectHandle twice[] = {adopted[0], adopted[1], adopted[0]};
    CHECK(error(twice) == ErrorCode::InvalidArgument);
    CHECK(unchanged());
    const ObjectHandle settings = world.LevelWorldSettings(level);
    if (!settings.IsNull()) {
        const ObjectHandle guarded[] = {adopted[0], settings};
        CHECK(error(guarded) == ErrorCode::InvalidArgument);
        CHECK(unchanged());
    }

    // 다른 hold가 이미 잡은 Actor가 섞여도 같다.
    {
        Array<ObjectHandle> nodes(env.allocator);
        REQUIRE(world.CollectSubtree(adopted[1], nodes));
        auto other = world.Objects().HoldSlots(world.Access(), nodes.View());
        REQUIRE(other);
        CHECK(error(adopted) == ErrorCode::InvalidArgument);
        CHECK(unchanged());
    }

    // 비지 않은 hold는 받지 않는다.
    const ObjectHandle first[] = {adopted[0]};
    const ObjectHandle second[] = {adopted[1]};
    CHECK(error(first) == ErrorCode::None);
    CHECK(error(second) == ErrorCode::InvalidArgument);
    CHECK(world.GetActorState(adopted[1]).Value() != ActorState::PendingDestroy);
    CHECK(log.count == 0);
    hold.Release();
    REQUIRE(world.Shutdown());

    ListWorld game(11, WorldKind::Game);
    REQUIRE(game.Ready());
    auto actor = game.world->SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    ObjectSlotHold unused;
    const ObjectHandle actors[] = {actor.Value()};
    CHECK(game.world->DestroyActors(actors, unused).Error() == ErrorCode::Unsupported);
    REQUIRE(game.world->Shutdown());
}

} // namespace world_actor_list_tests_file
