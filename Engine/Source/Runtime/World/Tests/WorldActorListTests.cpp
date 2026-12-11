#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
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

// Subsystem Initialize(hook 깊이) 안 옮기기 결과다.
ErrorCode hookMoveError = ErrorCode::None;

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
    bool ListsAre(ObjectHandle level, Span<const ObjectHandle> placed,
                  Span<const ObjectHandle> spawned) noexcept {
        auto same = world->With<Level>(level, [&](Level& value) noexcept {
            if (value.Actors().Size() != placed.Size() ||
                value.SpawnedActors().Size() != spawned.Size()) {
                return false;
            }

            for (usize index = 0; index < placed.Size(); ++index) {
                if (value.Actors()[index] != placed[index]) {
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
                                   return value.Actors().Size() == 1 &&
                                          value.Actors()[0] == placed[0];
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
                                   return value.Actors().Size() == 1 &&
                                          value.Actors()[0] == placed[0];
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
        const WorldSubsystemType subsystems[] = {
            rocks::MakeSubsystemType<WorldSubsystem, ListMoveSubsystem>("ListMove")};
        ListWorld hooked(3, WorldKind::Editor, subsystems);
        REQUIRE(hooked.Ready());
        CHECK(hookMoveError == ErrorCode::Busy);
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

} // namespace world_actor_list_tests_file
