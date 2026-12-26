#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <World/ActorReplication.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/PlacedNetActors.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSaveSource.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <stdio.h>

// 레벨에 놓인 Actor의 명단 시험이다(Docs/Design/EngineRuntime 44.16절, 게임 네트워킹 6.50절):
// 무엇을 적는지, 두 World가 같은 것을 얻는지, Placed 알림의 때, 되돌림, 배치 펼치기, 저장, 재생성,
// 다시 올리기의 부탁이다.
namespace rocks::world_placed_net_actor_tests_file {

using test::NFailAllocator;
using world_fixture::FlaggedArmActor;
using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabOverrideTag;

namespace {

constexpr double RosterStep = 1.0 / 60.0;
constexpr AssetId MapAsset{Guid{0x524f535445520000ull, 1}};
constexpr Guid SomeInstance{0x524f535445520000ull, 2};
constexpr int32 SomeCell = 7;
// 저장이 옮긴 자리다(cm).
constexpr double SavedX = 900.0;
// PlacedActor가 선언한 component의 차례다.
constexpr uint16 BaseIndex = 1;
constexpr uint16 ArmIndex = 2;
constexpr uint16 MountIndex = 3;
constexpr uint32 DeclaredComponents = 3;

// 알림과 hook을 온 차례로 적는다.
struct RosterEvent {
    enum class Kind : uint8 {
        Notice,
        Registered,
        Awake
    };

    Kind kind = Kind::Notice;
    ActorNoticeKind notice = ActorNoticeKind::Placed;
    ObjectHandle actor;
    // 그때의 상태다.
    double rootX = 0.0;
    bool attached = false;
    bool authority = false;
};

struct RosterLog {
    static constexpr usize Capacity = 128;

    static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
        RosterEvent event;
        event.notice = notice.kind;
        static_cast<RosterLog*>(context)->Add(world, notice.actor, event);
    }

    static Result<void> OnMoment(PlacedActor& actor, PlacedActor::Moment moment,
                                 void* user) noexcept {
        auto& self = *static_cast<RosterLog*>(user);
        if (moment == PlacedActor::Moment::Score) {
            return Result<void>::Success();
        }

        RosterEvent event;
        event.kind = moment == PlacedActor::Moment::Registered ? RosterEvent::Kind::Registered
                                                               : RosterEvent::Kind::Awake;
        self.Add(actor.GetWorld(), actor.Handle(), event);
        return moment == PlacedActor::Moment::Awake && actor.Handle() == self.failing
                   ? Result<void>::Failure(ErrorCode::DependencyFailed)
                   : Result<void>::Success();
    }

    void Add(World& world, ObjectHandle actor, RosterEvent event) noexcept {
        event.actor = actor;
        event.authority = world.HasActorAuthority(actor);
        ObjectHandle base{};
        ObjectHandle mount{};
        (void)world.With<PlacedActor>(actor, [&](PlacedActor& value) noexcept {
            base = value.base.Handle();
            mount = value.mount.Handle();
        });
        (void)world.With<SceneComponent>(
            base, [&](SceneComponent& value) noexcept { event.rootX = value.WorldLocation().x; });
        (void)world.With<SceneComponent>(mount, [&](SceneComponent& value) noexcept {
            event.attached = value.Parent() == base;
        });
        CHECK(count < Capacity);
        if (count < Capacity) {
            events[count++] = event;
        }
    }

    usize Count(ActorNoticeKind kind, ObjectHandle actor = {}) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            const RosterEvent& event = events[index];
            found += event.kind == RosterEvent::Kind::Notice && event.notice == kind &&
                             (actor.IsNull() || event.actor == actor)
                         ? 1u
                         : 0u;
        }

        return found;
    }

    // 조건에 맞는 첫 자리다. 없으면 count다.
    template <class Predicate>
    usize First(Predicate&& predicate) const noexcept {
        usize index = 0;
        while (index < count && !predicate(events[index])) {
            ++index;
        }

        return index;
    }

    RosterEvent events[Capacity];
    usize count = 0;
    // 이 Actor의 OnAwake가 실패한다.
    ObjectHandle failing;
};

// 정해 둔 대로 되살리는 저장이다.
class RosterSave final : public WorldSaveSource {
public:
    struct Entry {
        Guid entity;
        SavedActorArrival arrival;
    };

    struct Destroyed {
        Guid entity;
        bool onClients = false;
    };

    Result<void> OnMainLevelPreparing(World&, AssetId) noexcept override {
        return Result<void>::Success();
    }

    bool HasSavedValues() const noexcept override {
        return false;
    }

    bool IsRespawning() const noexcept override {
        return false;
    }

    Result<void> ApplySavedValues(ConstructionContext&,
                                  Span<const StagedSavedActor>) noexcept override {
        return Result<void>::Success();
    }

    SavedActorArrival OnActorArriving(World&, ObjectHandle, const Guid& entity) noexcept override {
        for (usize index = 0; index < entryCount; ++index) {
            if (entries[index].entity == entity) {
                return entries[index].arrival;
            }
        }

        return {};
    }

    void OnLevelReady(World&, ObjectHandle) noexcept override {
    }

    void OnPrefabSpawned(World&, const SpawnedPrefabInstance&) noexcept override {
    }

    void OnActorDestroyed(World&, ObjectHandle, const Guid& entity,
                          bool onClients) noexcept override {
        CHECK(destroyedCount < 4);
        if (destroyedCount < 4) {
            destroyed[destroyedCount++] = {entity, onClients};
        }
    }

    Entry entries[4];
    usize entryCount = 0;
    Destroyed destroyed[4];
    usize destroyedCount = 0;
};

struct PlacedParts {
    ObjectHandle base;
    ObjectHandle arm;
    ObjectHandle mount;
};

PlacedParts PartsOf(World& world, ObjectHandle actor) noexcept {
    PlacedParts parts;
    CHECK(world.With<PlacedActor>(actor, [&](PlacedActor& value) noexcept {
        parts = {value.base.Handle(), value.arm.Handle(), value.mount.Handle()};
    }));
    return parts;
}

// 저장한 레벨의 Actor와 그 저장된 ID다.
enum RosterMember : usize {
    // 복제하고 위치도 복제한다.
    MemberPlain,
    // 복제하고 위치는 복제하지 않는다. arm은 복제 표지를 켰고 배치도 복제한다.
    MemberFlagged,
    // 복제하지 않는다.
    MemberLocal,
    MemberCount
};

struct RosterScene {
    RosterScene() noexcept
        : failing(allocator), types(allocator), modules(types, allocator), bytes(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() && Author();
    }

    ~RosterScene() {
        PlacedActor::SetHook(nullptr, nullptr);
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(bool authority, WorldKind kind = WorldKind::Game) noexcept {
        WorldDesc desc;
        desc.name = authority ? "RosterServer" : "RosterClient";
        desc.context = {0x524f5354ull, ++worlds};
        desc.timeStep = {RosterStep, 0.25, 8};
        desc.kind = kind;
        desc.hasAuthority = authority;
        auto created = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (!created || !created.Value()->Initialize()) {
            return {};
        }

        return Move(created.Value());
    }

    // 레벨 하나를 만들어 저장한다.
    bool Author() noexcept {
        UniquePtr<World> world = MakeWorld(true);
        if (!world) {
            return false;
        }

        auto level = world->CreateLevel("Roster");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto plain = world->SpawnActor<PlacedActor>(params);
        auto flagged = world->SpawnActor<FlaggedArmActor>(params);
        auto local = world->SpawnActor<PlacedActor>(params);
        if (!plain || !flagged || !local) {
            return false;
        }

        const auto replicate = [&](ObjectHandle actor, bool transform) noexcept {
            return world
                ->With<Actor>(actor,
                              [&](Actor& value) noexcept -> Result<void> {
                                  if (auto set = value.SetReplicateTransform(transform); !set) {
                                      return set;
                                  }

                                  return value.SetReplicated(true);
                              })
                .IsOk();
        };
        const bool set = replicate(plain.Value(), true) && replicate(flagged.Value(), false) &&
                         world
                             ->With<SceneComponent>(PartsOf(*world, flagged.Value()).arm,
                                                    [](SceneComponent& value) noexcept {
                                                        return value.SetReplicateTransform(true);
                                                    })
                             .IsOk();
        entities[MemberPlain] = world->GetEntityId(plain.Value());
        entities[MemberFlagged] = world->GetEntityId(flagged.Value());
        entities[MemberLocal] = world->GetEntityId(local.Value());
        auto saved = SaveObjectGraph(allocator, world->Objects(), world->Access(), level.Value());
        if (!set || !saved) {
            return false;
        }

        bytes = Move(saved.Value());
        return world->Shutdown().IsOk();
    }

    Result<RootRef<Object>> Load(World& world) noexcept {
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        return LoadObjectGraph(allocator, world.Objects(), types, world.Access(), bytes.View(),
                               options);
    }

    static LevelAdoptOptions MapOptions(const Guid& instance = {}) noexcept {
        LevelAdoptOptions options;
        options.levelAsset = MapAsset;
        options.levelInstanceGuid = instance;
        return options;
    }

    // 편입까지만 한다.
    Result<ObjectHandle> Adopt(World& world, LevelAdoptOptions options = MapOptions()) noexcept {
        auto root = Load(world);
        if (!root) {
            return Result<ObjectHandle>::Failure(root.Error());
        }

        auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
        return adopted ? Result<ObjectHandle>::Success(adopted.Value().level)
                       : Result<ObjectHandle>::Failure(adopted.Error());
    }

    // 다 올린 레벨이다. 실패하면 null이다.
    ObjectHandle Open(World& world, LevelAdoptOptions options = MapOptions()) noexcept {
        auto level = Adopt(world, Move(options));
        CHECK(level);
        if (!level) {
            return {};
        }

        CHECK(world.NotifyLevelAdoptionFinished(level.Value()));
        return level.Value();
    }

    ObjectHandle Find(World& world, RosterMember member) noexcept {
        return world.FindActorByEntityId(entities[member]);
    }

    SystemAllocator allocator;
    NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    Array<uint8> bytes;
    Guid entities[MemberCount];
    uint64 worlds = 0;
    bool ready = false;
};

bool MovedByServer(World& world, ObjectHandle component) noexcept {
    auto moved = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.IsMovedByServer(); });
    CHECK(moved);
    return moved && moved.Value();
}

bool IsBefore(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

} // namespace

// 복제를 켠 채 저장된 Actor만, ID의 차례로 적는다. 부분에는 자기 복제 필드가 있거나 표지를 켠
// component만 들고, 배치 번호는 복제하지 않는 Actor의 component도 갖는다.
TEST(PlacedNetActors_ListsReplicatedActorsInIdOrder) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    const ObjectHandle level = scene.Open(*world);
    REQUIRE(!level.IsNull());
    const LevelRosterState state = world->GetLevelRosterState(level);
    CHECK(state.kept && state.IsComplete() && state.failedPlacements == 0);
    CHECK(world->RemovedNetActors(level).IsEmpty());
    const Span<const PlacedNetActor> actors = world->PlacedNetActors(level);
    REQUIRE(actors.Size() == 2);
    CHECK(IsBefore(actors[0].entity, actors[1].entity));

    const ObjectHandle plain = scene.Find(*world, MemberPlain);
    const ObjectHandle flagged = scene.Find(*world, MemberFlagged);
    const ObjectHandle local = scene.Find(*world, MemberLocal);
    REQUIRE(!plain.IsNull() && !flagged.IsNull() && !local.IsNull());
    CHECK(world->IsPlacedNetActor(plain) && world->IsPlacedNetActor(flagged));
    CHECK(!world->IsPlacedNetActor(local));
    CHECK(world->FindPlacedNetActor(level, scene.entities[MemberLocal]) == nullptr);
    CHECK(world->FindPlacedNetActor(world->PersistentLevel(), scene.entities[MemberPlain]) ==
          nullptr);

    const PlacedNetActor* first = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
    const PlacedNetActor* second = world->FindPlacedNetActor(level, scene.entities[MemberFlagged]);
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->actor == plain && first->type == ObjectTypeIdOf<PlacedActor>());
    CHECK(second->actor == flagged && second->type == ObjectTypeIdOf<FlaggedArmActor>());
    CHECK(first->replicateTransform && !second->replicateTransform);
    CHECK(!first->restored && !second->restored);
    CHECK(first->componentCount == DeclaredComponents);
    CHECK(second->componentCount == DeclaredComponents);
    // 두 클래스의 구성은 같다.
    CHECK(first->componentTypes != 0 && first->componentTypes == second->componentTypes);

    const Span<const PlacedNetPart> parts = world->PlacedNetParts(level);
    REQUIRE(parts.Size() == 3);
    REQUIRE(first->partCount == 1 && second->partCount == 2);
    const PlacedNetPart& mount = parts[first->firstPart];
    CHECK(mount.component == PartsOf(*world, plain).mount);
    CHECK(mount.type == ObjectTypeIdOf<PlacedMount>());
    CHECK(mount.placedIndex == MountIndex);
    CHECK(mount.ownFields && !mount.replicated && !mount.replicateTransform);
    const PlacedNetPart& arm = parts[second->firstPart];
    CHECK(arm.component == PartsOf(*world, flagged).arm);
    CHECK(arm.placedIndex == ArmIndex);
    CHECK(!arm.ownFields && arm.replicated && arm.replicateTransform);
    CHECK(parts[second->firstPart + 1].placedIndex == MountIndex);

    const PlacedParts localParts = PartsOf(*world, local);
    CHECK(world->GetPlacedIndex(localParts.base) == BaseIndex);
    CHECK(world->GetPlacedIndex(localParts.arm) == ArmIndex);
    CHECK(world->GetPlacedIndex(localParts.mount) == MountIndex);
    CHECK(world->FindPlacedComponent(local, MountIndex) == localParts.mount);
    CHECK(world->FindPlacedComponent(local, 0).IsNull());
    CHECK(world->FindPlacedComponent(local, MountIndex + 1).IsNull());
    // 실행 중에 더한 것은 번호가 없고, 앞의 것을 빼도 뒤의 번호는 그대로다.
    auto added = world->AddComponent<SceneComponent>(local);
    REQUIRE(added);
    CHECK(world->GetPlacedIndex(added.Value()) == 0);
    REQUIRE(world->DestroyComponent(localParts.arm));
    REQUIRE(world->Settle());
    CHECK(world->FindPlacedComponent(local, ArmIndex).IsNull());
    CHECK(world->FindPlacedComponent(local, MountIndex) == localParts.mount);
    CHECK(world->GetPlacedIndex(localParts.arm) == 0);
    REQUIRE(world->Shutdown());
}

// 서버는 켜야 적고, 이미 올린 레벨에는 뒤에 켜도 생기지 않는다. key가 없는 레벨과 편집 World는
// 언제나 적지 않는다.
TEST(PlacedNetActors_KeptOnlyWhenAsked) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool keeps : {false, true}) {
        for (const bool keyed : {false, true}) {
            UniquePtr<World> world = scene.MakeWorld(true);
            REQUIRE(world);
            world->SetKeepsPlacedNetActors(keeps);
            const ObjectHandle level =
                scene.Open(*world, keyed ? RosterScene::MapOptions() : LevelAdoptOptions{});
            REQUIRE(!level.IsNull());
            CHECK((world->GetLevelNetKey(level) != Guid{}) == keyed);
            world->SetKeepsPlacedNetActors(true);
            const bool kept = keeps && keyed;
            CHECK(world->GetLevelRosterState(level).kept == kept);
            CHECK(world->PlacedNetActors(level).Size() == (kept ? 2u : 0u));
            const ObjectHandle plain = scene.Find(*world, MemberPlain);
            CHECK(world->IsPlacedNetActor(plain) == kept);
            CHECK(world->GetPlacedIndex(PartsOf(*world, plain).mount) == MountIndex);
            REQUIRE(world->Shutdown());
        }
    }

    UniquePtr<World> edited = scene.MakeWorld(true, WorldKind::Editor);
    REQUIRE(edited);
    edited->SetKeepsPlacedNetActors(true);
    const ObjectHandle level = scene.Open(*edited);
    REQUIRE(!level.IsNull());
    CHECK(!edited->GetLevelRosterState(level).kept);
    REQUIRE(edited->Shutdown());

    // key가 없는 레벨의 Actor는 클라이언트에서도 자기 것이다. 서버가 실행 중에 생긴 것으로 보낸다.
    UniquePtr<World> client = scene.MakeWorld(false);
    REQUIRE(client);
    const ObjectHandle unkeyed = scene.Open(*client, LevelAdoptOptions{});
    REQUIRE(!unkeyed.IsNull());
    CHECK(!client->GetLevelRosterState(unkeyed).kept);
    CHECK(!client->IsActorReceived(scene.Find(*client, MemberPlain)));
    REQUIRE(client->Shutdown());
}

// 서버와 클라이언트는 같은 레벨에서 같은 key와 같은 명단을 얻는다. 클라이언트의 것은 서버가 정하는
// Actor이고, 첫 hook부터 그렇다.
TEST(PlacedNetActors_ClientListsTheSameAndHoldsThem) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> server = scene.MakeWorld(true);
    UniquePtr<World> client = scene.MakeWorld(false);
    REQUIRE(server && client);
    server->SetKeepsPlacedNetActors(true);
    for (const Guid& instance : {Guid{}, SomeInstance}) {
        const ObjectHandle serverLevel = scene.Open(*server, RosterScene::MapOptions(instance));
        RosterLog log;
        PlacedActor::SetHook(&RosterLog::OnMoment, &log);
        const ObjectHandle clientLevel = scene.Open(*client, RosterScene::MapOptions(instance));
        PlacedActor::SetHook(nullptr, nullptr);
        REQUIRE(!serverLevel.IsNull() && !clientLevel.IsNull());
        CHECK(server->GetLevelNetKey(serverLevel) != Guid{});
        CHECK(server->GetLevelNetKey(serverLevel) == client->GetLevelNetKey(clientLevel));
        const Span<const PlacedNetActor> ours = client->PlacedNetActors(clientLevel);
        const Span<const PlacedNetActor> theirs = server->PlacedNetActors(serverLevel);
        REQUIRE(ours.Size() == 2 && theirs.Size() == 2);
        const Span<const PlacedNetPart> ourParts = client->PlacedNetParts(clientLevel);
        const Span<const PlacedNetPart> theirParts = server->PlacedNetParts(serverLevel);
        for (usize index = 0; index < ours.Size(); ++index) {
            CHECK(ours[index].entity == theirs[index].entity);
            CHECK(ours[index].type == theirs[index].type);
            CHECK(ours[index].componentCount == theirs[index].componentCount);
            CHECK(ours[index].componentTypes == theirs[index].componentTypes);
            CHECK(ours[index].replicateTransform == theirs[index].replicateTransform);
            REQUIRE(ours[index].partCount == theirs[index].partCount);
            for (uint32 part = 0; part < ours[index].partCount; ++part) {
                const PlacedNetPart& our = ourParts[ours[index].firstPart + part];
                const PlacedNetPart& their = theirParts[theirs[index].firstPart + part];
                CHECK(our.type == their.type && our.placedIndex == their.placedIndex);
                CHECK(our.replicated == their.replicated && our.ownFields == their.ownFields);
                CHECK(client->IsComponentReceived(our.component));
                CHECK(!server->IsComponentReceived(their.component));
            }

            const ObjectHandle actor = ours[index].actor;
            CHECK(client->IsActorReceived(actor) && client->IsActorHeldByServer(actor));
            CHECK(client->IsActorMovedByServer(actor) == ours[index].replicateTransform);
            CHECK(!server->IsActorReceived(theirs[index].actor));
            const PlacedParts parts = PartsOf(*client, actor);
            CHECK(MovedByServer(*client, parts.base) == ours[index].replicateTransform);
            CHECK(MovedByServer(*client, parts.arm) != ours[index].replicateTransform);
            CHECK(!MovedByServer(*client, parts.mount));
        }

        // 복제하지 않는 것 하나만 이쪽이 정한다. 셋이 등록과 깨기를 한 번씩 알렸다.
        usize owned = 0;
        for (usize index = 0; index < log.count; ++index) {
            owned += log.events[index].authority ? 1u : 0u;
            CHECK(log.events[index].authority ==
                  !client->IsPlacedNetActor(log.events[index].actor));
        }

        CHECK(log.count == 6 && owned == 2);
    }

    REQUIRE(server->Shutdown());
    REQUIRE(client->Shutdown());
}

// key는 인스턴스, 에셋, 셀마다 다르고 이 World의 Level이 아니면 빈 값이다.
TEST(PlacedNetActors_KeysTellLevelsApart) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    const auto options = [](usize index) noexcept {
        LevelAdoptOptions made =
            RosterScene::MapOptions(index == 2 || index == 3 ? SomeInstance : Guid{});
        if (index == 1) {
            made.levelAsset = AssetId{Guid{MapAsset.value.high, MapAsset.value.low + 1}};
        } else if (index == 3) {
            made.levelAsset = AssetId{};
        } else if (index == 4) {
            made.streamingCell = SomeCell;
        }

        return made;
    };
    Guid keys[5];
    for (usize index = 0; index < 5; ++index) {
        const ObjectHandle level = scene.Open(*world, options(index));
        REQUIRE(!level.IsNull());
        keys[index] = world->GetLevelNetKey(level);
        CHECK(keys[index] != Guid{});
        for (usize earlier = 0; earlier < index; ++earlier) {
            CHECK(keys[index] != keys[earlier]);
        }

        REQUIRE(world->DestroyLevel(level));
        REQUIRE(world->Settle());
        CHECK(world->GetLevelNetKey(level) == Guid{});
        CHECK(world->PlacedNetActors(level).IsEmpty() && world->PlacedNetParts(level).IsEmpty());
        CHECK(!world->GetLevelRosterState(level).kept);
        // 같은 레벨을 다시 올리면 같은 key다.
        const ObjectHandle again = scene.Open(*world, options(index));
        CHECK(world->GetLevelNetKey(again) == keys[index]);
        REQUIRE(world->DestroyLevel(again));
        REQUIRE(world->Settle());
    }

    CHECK(world->GetLevelNetKey(world->PersistentLevel()) == Guid{});
    REQUIRE(world->Shutdown());
}

// Placed는 묶음의 부착을 맺은 뒤, 저장한 자리와 파괴를 반영하거나 어느 hook이 돌기 앞에 모두 온다.
TEST(PlacedNetActors_PlacedComesBeforeSavedStateAndHooks) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    RosterSave save;
    save.entries[0].entity = scene.entities[MemberPlain];
    save.entries[0].arrival.placeRoot = true;
    save.entries[0].arrival.restored = true;
    save.entries[0].arrival.rootWorld.translation = Vec3d(SavedX, 0.0, 0.0);
    save.entries[1].entity = scene.entities[MemberFlagged];
    save.entries[1].arrival.removed = true;
    save.entries[1].arrival.replicated = true;
    save.entryCount = 2;
    REQUIRE(world->SetSaveSource(&save));
    REQUIRE(world->BeginPlay());
    RosterLog log;
    REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
    PlacedActor::SetHook(&RosterLog::OnMoment, &log);
    const ObjectHandle level = scene.Open(*world);
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE(!level.IsNull());

    CHECK(log.Count(ActorNoticeKind::Placed) == 2);
    const usize lastPlaced = 1;
    for (usize index = 0; index <= lastPlaced; ++index) {
        const RosterEvent& event = log.events[index];
        CHECK(event.kind == RosterEvent::Kind::Notice && event.notice == ActorNoticeKind::Placed);
        CHECK(event.attached && event.rootX == 0.0);
        // 알릴 때는 이미 그 뒤의 변화도 알리는 Actor다.
        CHECK(world->IsPlacedNetActor(event.actor) || !world->IsActorAnnounced(event.actor));
    }

    const ObjectHandle plain = scene.Find(*world, MemberPlain);
    REQUIRE(!plain.IsNull());
    const usize awake = log.First([&](const RosterEvent& event) noexcept {
        return event.kind == RosterEvent::Kind::Awake && event.actor == plain;
    });
    REQUIRE(awake < log.count);
    CHECK(awake > lastPlaced && log.events[awake].rootX == SavedX);
    const PlacedNetActor* moved = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
    REQUIRE(moved != nullptr);
    CHECK(moved->restored && moved->actor == plain);

    // 저장에서 없어진 것은 깨우지 않고 지운다. 명단에는 빈 자리가 남는다.
    REQUIRE(world->Tick(RosterStep));
    const PlacedNetActor* removed = world->FindPlacedNetActor(level, scene.entities[MemberFlagged]);
    REQUIRE(removed != nullptr);
    CHECK(removed->actor.IsNull() && removed->partCount == 2);
    CHECK(world->RemovedNetActors(level).IsEmpty());
    CHECK(scene.Find(*world, MemberFlagged).IsNull());
    CHECK(log.Count(ActorNoticeKind::Ending) == 1);
    CHECK(log.Count(ActorNoticeKind::Starting, plain) == 1);
    CHECK(log.Count(ActorNoticeKind::Placed) == 2);
    REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
    REQUIRE(world->SetSaveSource(nullptr));
    REQUIRE(world->Shutdown());
}

// 명단에 없던 Actor의 끝은, 클라이언트도 알아야 했던 것만 따로 남는다.
TEST(PlacedNetActors_KeepsRemovedActorsClientsMustKnow) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool replicated : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        RosterSave save;
        save.entries[0].entity = scene.entities[MemberLocal];
        save.entries[0].arrival.removed = true;
        save.entries[0].arrival.replicated = replicated;
        save.entryCount = 1;
        REQUIRE(world->SetSaveSource(&save));
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        const Span<const Guid> removed = world->RemovedNetActors(level);
        REQUIRE(removed.Size() == (replicated ? 1u : 0u));
        CHECK(!replicated || removed[0] == scene.entities[MemberLocal]);
        CHECK(world->GetLevelRosterState(level).IsComplete());
        CHECK(world->PlacedNetActors(level).Size() == 2);
        REQUIRE(world->SetSaveSource(nullptr));
        REQUIRE(world->Shutdown());
    }
}

// 편입부터 시작할 때까지의 변화도 알린다. 명단에 없는 Actor는 시작한 뒤부터다.
TEST(PlacedNetActors_AnnouncesChangesBeforeTheStart) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    RosterLog log;
    REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
    // World가 시작하지 않아 Actor도 시작하지 않는다.
    const ObjectHandle level = scene.Open(*world);
    REQUIRE(!level.IsNull());
    const ObjectHandle plain = scene.Find(*world, MemberPlain);
    const ObjectHandle flagged = scene.Find(*world, MemberFlagged);
    const ObjectHandle local = scene.Find(*world, MemberLocal);
    CHECK(world->IsActorAnnounced(plain) && !world->IsActorStartAnnounced(plain));
    CHECK(!world->IsActorAnnounced(local));
    for (const ObjectHandle actor : {plain, local}) {
        log.count = 0;
        const bool heard = actor == plain;
        REQUIRE(world->With<Actor>(actor,
                                   [&](Actor& value) noexcept { return value.SetOwner(flagged); }));
        CHECK(log.Count(ActorNoticeKind::OwnerChanged, actor) == (heard ? 1u : 0u));
        REQUIRE(world->AddComponent<SceneComponent>(actor));
        CHECK(log.Count(ActorNoticeKind::ComponentAdded, actor) == (heard ? 1u : 0u));
        REQUIRE(world->DestroyComponent(PartsOf(*world, actor).arm));
        REQUIRE(world->Settle());
        CHECK(log.Count(ActorNoticeKind::ComponentRemoving, actor) == (heard ? 1u : 0u));
        REQUIRE(world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.SetReplicateTransform(false); }));
        CHECK(log.Count(ActorNoticeKind::ReplicationChanged, actor) == (heard ? 1u : 0u));
        REQUIRE(world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.StopReplication(true); }));
        CHECK(log.Count(ActorNoticeKind::ReplicationStopped, actor) == (heard ? 1u : 0u));
        CHECK(log.Count(ActorNoticeKind::Starting) == 0);
        REQUIRE(world->DestroyActor(actor));
        REQUIRE(world->Settle());
        CHECK(log.Count(ActorNoticeKind::Ending, actor) == (heard ? 1u : 0u));
        CHECK(log.Count(ActorNoticeKind::Placed) == 0);
    }

    // 시작은 전처럼 한 번 알린다.
    log.count = 0;
    REQUIRE(world->BeginPlay());
    REQUIRE(world->Tick(RosterStep));
    CHECK(log.Count(ActorNoticeKind::Starting, flagged) == 1);
    CHECK(world->IsActorStartAnnounced(flagged) && world->IsActorAnnounced(flagged));
    REQUIRE(world->DestroyActor(flagged));
    REQUIRE(world->Settle());
    CHECK(log.Count(ActorNoticeKind::Ending, flagged) == 1);
    REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
    REQUIRE(world->Shutdown());
}

// 편입의 어느 할당이 실패해도 명단은 편입과 함께 있거나 함께 없다.
TEST(PlacedNetActors_FailedAdoptionLeavesNothing) {
    RosterScene scene;
    REQUIRE(scene.ready);
    constexpr uint64 MaxAttempts = 2000;
    for (const bool authority : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(authority);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        RosterLog log;
        REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
        usize failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
            auto root = scene.Load(*world);
            REQUIRE(root);
            const ObjectHandle level = root.Value().Handle();
            log.count = 0;
            scene.failing.FailOnAttempt(attempt);
            auto adopted = world->AdoptLevel(Move(root.Value()), RosterScene::MapOptions());
            finished = scene.failing.Attempts() < attempt;
            scene.failing.DisableFailure();
            if (!adopted) {
                ++failures;
                CHECK(log.count == 0);
                CHECK(!world->GetLevelRosterState(level).kept);
                CHECK(world->PlacedNetActors(level).IsEmpty());
                CHECK(scene.Find(*world, MemberPlain).IsNull());
                REQUIRE(world->Settle());
                continue;
            }

            // Actor를 World에 넣은 뒤의 실패는 그 Actor만 없앤다. 자리는 남는다.
            CHECK(log.Count(ActorNoticeKind::Placed) == 2);
            CHECK(world->PlacedNetActors(level).Size() == 2);
            CHECK(world->GetLevelRosterState(level).IsComplete());
            REQUIRE(world->DestroyLevel(level));
            REQUIRE(world->Settle());
        }

        CHECK(finished && failures > 3);
        REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
        REQUIRE(world->Shutdown());
    }
}

// hook이 실패한 Actor의 자리는 비지만 명단은 온전하다.
TEST(PlacedNetActors_FailedHookLeavesAnEmptyPlace) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    // 실패할 Actor를 Placed에서 고른다.
    struct Chooser {
        static void Hear(void* context, World& target, const ActorNotice& notice) noexcept {
            auto& self = *static_cast<Chooser*>(context);
            if (notice.kind == ActorNoticeKind::Placed &&
                target.GetEntityId(notice.actor) == self.entity) {
                self.log.failing = notice.actor;
            }
        }

        RosterLog log;
        Guid entity;
    } chooser;
    chooser.entity = scene.entities[MemberPlain];
    REQUIRE(world->AddActorObserver(&Chooser::Hear, &chooser));
    PlacedActor::SetHook(&RosterLog::OnMoment, &chooser.log);
    const ObjectHandle level = scene.Open(*world);
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE(!level.IsNull());
    REQUIRE(world->Settle());
    const PlacedNetActor* failed = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
    REQUIRE(failed != nullptr);
    CHECK(!chooser.log.failing.IsNull() && failed->actor.IsNull());
    CHECK(failed->componentCount == DeclaredComponents);
    CHECK(world->GetLevelRosterState(level).IsComplete());
    REQUIRE(world->RemoveActorObserver(&Chooser::Hear, &chooser));
    REQUIRE(world->Shutdown());
}

// 클라이언트에서 없앤 배치 Actor는 다시 켤 수 없다. 레벨이 주지 않은 것과, 남기고 끝낸 것은 된다.
TEST(PlacedNetActors_GoneOnClientsStaysOff) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    RosterSave save;
    REQUIRE(world->SetSaveSource(&save));
    REQUIRE(!scene.Open(*world).IsNull());
    auto runtime = world->SpawnActor<PlacedActor>();
    REQUIRE(runtime);
    const ObjectHandle plain = scene.Find(*world, MemberPlain);
    const ObjectHandle flagged = scene.Find(*world, MemberFlagged);
    const ObjectHandle local = scene.Find(*world, MemberLocal);
    const auto stop = [&](ObjectHandle actor, bool keep) noexcept {
        return world->With<Actor>(
            actor, [keep](Actor& value) noexcept { return value.StopReplication(keep); });
    };
    const auto start = [&](ObjectHandle actor) noexcept {
        return world->With<Actor>(actor,
                                  [](Actor& value) noexcept { return value.SetReplicated(true); });
    };
    REQUIRE(start(runtime.Value()));
    CHECK(world->TellsClientsOfDestroy(plain) && !world->TellsClientsOfDestroy(local));
    REQUIRE(stop(plain, false));
    REQUIRE(stop(flagged, true));
    REQUIRE(stop(runtime.Value(), false));
    CHECK(world->IsActorGoneOnClients(plain));
    CHECK(!world->IsActorGoneOnClients(flagged));
    CHECK(!world->IsActorGoneOnClients(runtime.Value()));
    CHECK(start(plain).Error() == ErrorCode::InvalidArgument);
    CHECK(!world->WantsActorReplication(plain));
    CHECK(start(runtime.Value()));
    // 파괴를 저장하는 쪽에 클라이언트도 알아야 하는지를 함께 준다.
    CHECK(world->TellsClientsOfDestroy(plain) && !world->TellsClientsOfDestroy(flagged));
    for (const ObjectHandle actor : {plain, flagged, local, runtime.Value()}) {
        REQUIRE(world->DestroyActor(actor));
    }

    REQUIRE(save.destroyedCount == 3);
    CHECK(save.destroyed[0].entity == scene.entities[MemberPlain] && save.destroyed[0].onClients);
    CHECK(!save.destroyed[1].onClients && !save.destroyed[2].onClients);
    REQUIRE(world->Settle());
    REQUIRE(world->SetSaveSource(nullptr));
    REQUIRE(world->Shutdown());
}

namespace {

// 배치 하나마다 FlaggedArmActor 하나를 만드는 hook이다.
struct RosterExpander {
    static Result<uint32> Spawn(World& world, ObjectHandle level, Span<const uint32> elements,
                                void* user) noexcept {
        auto& self = *static_cast<RosterExpander*>(user);
        if (self.error != ErrorCode::None) {
            return Result<uint32>::Failure(self.error);
        }

        uint32 failed = 0;
        for (const uint32 element : elements) {
            if (element < self.skipBelow || !self.Adopt(world, level, element)) {
                ++failed;
            }
        }

        return Result<uint32>::Success(failed + self.reportedFailures);
    }

    bool Adopt(World& world, ObjectHandle level, uint32 element) noexcept {
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<FlaggedArmActor>());
        ObjectHandle subobjects[MaxClassSubobjects];
        if (!actor || !context.Value()->CreateDeclaredSubobjects(
                          actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects))) {
            return false;
        }

        auto staged = context.Value()->GetForWrite<Actor>(actor.Value());
        if (!staged || !staged.Value()->SetReplicated(true)) {
            return false;
        }

        RootRef<Object> held;
        const ObjectHandle root = actor.Value();
        if (!context.Value()->Commit(Span<const ObjectHandle>(&root, 1),
                                     Span<RootRef<Object>>(&held, 1))) {
            return false;
        }

        const Guid local{0x4558504eull, element + 1};
        ActorAdoptGroup group;
        group.actorCount = 1;
        ActorAdoptOptions options;
        options.level = level;
        options.fromLevel = true;
        options.entityIds = Span<const Guid>(&local, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        return world.AdoptActors(Span<RootRef<Object>>(&held, 1), options).IsOk();
    }

    Allocator& allocator;
    // 이보다 앞의 배치는 만들지 않는다.
    uint32 skipBelow = 0;
    // World에 넣은 뒤 hook이 실패한 것으로 알리는 수다.
    uint32 reportedFailures = 0;
    ErrorCode error = ErrorCode::None;
};

constexpr usize PlacementTotal = 3;

struct ExpansionCase {
    uint32 skipBelow = 0;
    uint32 reportedFailures = 0;
    ErrorCode hookError = ErrorCode::None;
    // 묶인 hook이 없는 타입의 배치 수다.
    usize unbound = 0;
    // 기대하는 결과다.
    usize listed = 0;
    uint32 missing = 0;
    ErrorCode error = ErrorCode::None;
};

} // namespace

// 배치를 펼친 Actor도 명단에 들고, 들지 못한 배치가 있으면 온전하지 않다. World에 넣은 뒤에 실패한
// 배치는 온전함을 해치지 않는다.
TEST(PlacedNetActors_ListsExpandedPlacements) {
    RosterScene scene;
    REQUIRE(scene.ready);
    const ExpansionCase cases[] = {
        {0, 0, ErrorCode::None, 0, 3, 0, ErrorCode::None},
        {0, 1, ErrorCode::None, 0, 3, 0, ErrorCode::None},
        {1, 0, ErrorCode::None, 0, 2, 1, ErrorCode::DependencyFailed},
        {0, 0, ErrorCode::NotReady, 0, 0, 3, ErrorCode::NotReady},
        {0, 0, ErrorCode::None, 2, 3, 2, ErrorCode::DependencyFailed},
    };
    for (const ExpansionCase& expansion : cases) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        RosterExpander expander{scene.allocator};
        expander.skipBelow = expansion.skipBelow;
        expander.reportedFailures = expansion.reportedFailures;
        expander.error = expansion.hookError;
        LevelPlacementHooks hooks;
        hooks.spawn = &RosterExpander::Spawn;
        hooks.user = &expander;
        REQUIRE(world->BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), hooks));
        RosterLog log;
        REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
        auto level = scene.Adopt(*world);
        REQUIRE(level);
        Array<InstancedStruct<>> placements(scene.allocator);
        for (usize index = 0; index < PlacementTotal + expansion.unbound; ++index) {
            InstancedStruct<> element;
            if (index < PlacementTotal) {
                REQUIRE(element.Emplace<PrefabOverridePoint>(scene.types, scene.allocator));
            } else {
                REQUIRE(element.Emplace<PrefabOverrideTag>(scene.types, scene.allocator));
            }

            REQUIRE(placements.TryPushBack(Move(element)));
        }

        REQUIRE(world->SetLevelPlacements(level.Value(), Move(placements)));
        REQUIRE(world->SpawnLevelPlacements(level.Value()));
        REQUIRE(world->NotifyLevelAdoptionFinished(level.Value()));
        CHECK(world->PlacedNetActors(level.Value()).Size() == 2 + expansion.listed);
        CHECK(log.Count(ActorNoticeKind::Placed) == 2 + expansion.listed);
        const LevelRosterState state = world->GetLevelRosterState(level.Value());
        CHECK(state.kept && state.failedPlacements == expansion.missing);
        CHECK(state.error == expansion.error);
        CHECK(state.IsComplete() == (expansion.error == ErrorCode::None));

        // 다 올린 뒤에 넣은 것은 들지 않는다.
        REQUIRE(expander.Adopt(*world, level.Value(), 100));
        CHECK(world->PlacedNetActors(level.Value()).Size() == 2 + expansion.listed);
        CHECK(log.Count(ActorNoticeKind::Placed) == 2 + expansion.listed);
        const Span<const PlacedNetActor> actors = world->PlacedNetActors(level.Value());
        for (usize index = 1; index < actors.Size(); ++index) {
            CHECK(IsBefore(actors[index - 1].entity, actors[index].entity));
        }

        REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
        REQUIRE(world->UnbindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id()));
        REQUIRE(world->Shutdown());
    }
}

namespace {

struct RosterRemap {
    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const auto& self = *static_cast<const RosterRemap*>(user);
        for (usize index = 0; index < self.count; ++index) {
            if (self.from[index] == old) {
                return self.to[index];
            }
        }

        return old;
    }

    void Add(ObjectHandle old, ObjectHandle fresh) noexcept {
        from[count] = old;
        to[count++] = fresh;
    }

    ObjectHandle from[4];
    ObjectHandle to[4];
    usize count = 0;
};

} // namespace

// 재생성한 Actor와 component는 명단의 자리와 배치 번호를 이어받는다. 대신할 것이 없는 부분은 빈다.
// Placed는 다시 오지 않는다.
TEST(PlacedNetActors_RegenerationKeepsPlaces) {
    RosterScene scene;
    REQUIRE(scene.ready);
    // 부분 하나를 대신할 것이 없는 경우도 본다.
    for (const bool losesMount : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        const ObjectHandle old = scene.Find(*world, MemberFlagged);
        const PlacedParts parts = PartsOf(*world, old);
        RosterLog log;
        REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
        ActorRegenerationRecord record(scene.allocator);
        REQUIRE(world->CaptureActorRegeneration(old, record));
        REQUIRE(world->EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
        const PlacedNetActor* place =
            world->FindPlacedNetActor(level, scene.entities[MemberFlagged]);
        REQUIRE(place != nullptr);
        CHECK(place->actor.IsNull());

        // 한 번 버려도 다음 것이 그 자리로 간다.
        auto dropped = world->SpawnActorForRegeneration(record.type, record);
        REQUIRE(dropped);
        CHECK(place->actor == dropped.Value() && world->IsPlacedNetActor(dropped.Value()));
        const ObjectHandle droppedActor = dropped.Value();
        REQUIRE(world->EndActorsForRegeneration(Span<const ObjectHandle>(&droppedActor, 1)));
        CHECK(place->actor.IsNull());
        auto fresh = world->SpawnActorForRegeneration(record.type, record);
        REQUIRE(fresh);
        CHECK(place->actor == fresh.Value());
        const PlacedParts freshParts = PartsOf(*world, fresh.Value());
        RosterRemap remap;
        remap.Add(old, fresh.Value());
        remap.Add(parts.base, freshParts.base);
        remap.Add(parts.arm, freshParts.arm);
        if (!losesMount) {
            remap.Add(parts.mount, freshParts.mount);
        }

        REQUIRE(world->RestoreActorRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap));
        REQUIRE(world->RemapRegeneratedHandles(&RosterRemap::Map, &remap));
        REQUIRE(world->FinishSpawning(fresh.Value()));
        CHECK(world->GetPlacedIndex(freshParts.base) == BaseIndex);
        CHECK(world->GetPlacedIndex(freshParts.arm) == ArmIndex);
        CHECK(world->GetPlacedIndex(freshParts.mount) == (losesMount ? 0 : MountIndex));
        const Span<const PlacedNetPart> listed = world->PlacedNetParts(level);
        CHECK(listed[place->firstPart].component == freshParts.arm);
        CHECK(listed[place->firstPart + 1].component ==
              (losesMount ? ObjectHandle{} : freshParts.mount));
        CHECK(listed[place->firstPart + 1].placedIndex == MountIndex);
        CHECK(log.Count(ActorNoticeKind::Placed) == 0);
        // 다른 Actor의 자리는 그대로다.
        const PlacedNetActor* other = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
        REQUIRE(other != nullptr);
        CHECK(listed[other->firstPart].component ==
              PartsOf(*world, scene.Find(*world, MemberPlain)).mount);
        REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
        REQUIRE(world->Shutdown());
    }
}

// 클라이언트에서 없앤 표시도 재생성이 옮긴다.
TEST(PlacedNetActors_RegenerationKeepsGoneOnClients) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    REQUIRE(!scene.Open(*world).IsNull());
    const ObjectHandle old = scene.Find(*world, MemberPlain);
    REQUIRE(world->With<Actor>(old,
                               [](Actor& value) noexcept { return value.StopReplication(false); }));
    ActorRegenerationRecord record(scene.allocator);
    REQUIRE(world->CaptureActorRegeneration(old, record));
    REQUIRE(world->EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    auto fresh = world->SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    RosterRemap remap;
    remap.Add(old, fresh.Value());
    REQUIRE(world->RestoreActorRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap));
    REQUIRE(world->RemapRegeneratedHandles(&RosterRemap::Map, &remap));
    REQUIRE(world->FinishSpawning(fresh.Value()));
    CHECK(world->IsActorGoneOnClients(fresh.Value()));
    CHECK(!world->WantsActorReplication(fresh.Value()));
    REQUIRE(world->Shutdown());
}

// 서버가 놓은 배치 Actor를 다시 받는다. 놓을 때 세기 시작한 수명은 멈춘다.
TEST(PlacedNetActors_ReclaimHoldsAReleasedActor) {
    constexpr double Life = 0.05;
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool reclaims : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(false);
        REQUIRE(world);
        REQUIRE(world->BeginPlay());
        REQUIRE(!scene.Open(*world).IsNull());
        const ObjectHandle plain = scene.Find(*world, MemberPlain);
        const ObjectHandle local = scene.Find(*world, MemberLocal);
        REQUIRE(world->Tick(RosterStep));
        REQUIRE(world->With<Actor>(plain,
                                   [](Actor& value) noexcept { return value.SetLifeSpan(Life); }));
        REQUIRE(world->ReleaseReceivedActor(plain));
        CHECK(!world->IsActorHeldByServer(plain) && world->IsActorReceived(plain));
        CHECK(!world->IsActorMovedByServer(plain));
        CHECK(world->ReclaimReceivedActor(local).Error() == ErrorCode::InvalidArgument);
        if (reclaims) {
            REQUIRE(world->ReclaimReceivedActor(plain));
            CHECK(world->IsActorHeldByServer(plain));
        }

        for (uint32 frame = 0; frame < 10; ++frame) {
            REQUIRE(world->Tick(RosterStep));
        }

        CHECK(world->GetActorState(plain).IsOk() == reclaims);
        CHECK(reclaims || world->ReclaimReceivedActor(plain).Error() == ErrorCode::StaleHandle);
        REQUIRE(world->Shutdown());
    }
}

namespace {

struct ReloadAsker {
    static bool Take(void* owner, World& world, ObjectHandle level) noexcept {
        auto& self = *static_cast<ReloadAsker*>(owner);
        ++self.calls;
        self.level = level;
        self.request = world.RequestLevelReload(level);
        self.add = world.AddLevelReloader(&Take, &world);
        self.remove = world.RemoveLevelReloader(&Take, owner);
        return self.takes;
    }

    bool takes = false;
    uint32 calls = 0;
    ObjectHandle level;
    Result<void> request = Result<void>::Success();
    Result<void> add = Result<void>::Success();
    Result<void> remove = Result<void>::Success();
};

} // namespace

// 다시 올리기의 부탁은 더한 차례로 묻고 처음 맡은 곳에서 멈춘다.
TEST(PlacedNetActors_AsksReloadersInOrder) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(false);
    REQUIRE(world);
    const ObjectHandle level = scene.Open(*world);
    REQUIRE(!level.IsNull());
    CHECK(world->RequestLevelReload(level).Error() == ErrorCode::NotFound);
    CHECK(world->RequestLevelReload({}).Error() == ErrorCode::StaleHandle);
    ReloadAsker first;
    ReloadAsker second;
    ReloadAsker third;
    second.takes = true;
    CHECK(world->AddLevelReloader(nullptr, &first).Error() == ErrorCode::InvalidArgument);
    CHECK(world->RemoveLevelReloader(nullptr, &first).Error() == ErrorCode::NotFound);
    for (ReloadAsker* asker : {&first, &second, &third}) {
        REQUIRE(world->AddLevelReloader(&ReloadAsker::Take, asker));
    }

    CHECK(world->AddLevelReloader(&ReloadAsker::Take, &first).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world->RequestLevelReload(level));
    CHECK(first.calls == 1 && second.calls == 1 && third.calls == 0);
    CHECK(second.level == level);
    // 묻는 동안에는 목록을 바꾸거나 다시 부탁할 수 없다.
    CHECK(first.request.Error() == ErrorCode::Busy && first.add.Error() == ErrorCode::Busy);
    CHECK(first.remove.Error() == ErrorCode::Busy);
    REQUIRE(world->RemoveLevelReloader(&ReloadAsker::Take, &second));
    CHECK(world->RemoveLevelReloader(&ReloadAsker::Take, &second).Error() == ErrorCode::NotFound);
    CHECK(world->RequestLevelReload(level).Error() == ErrorCode::NotFound);
    CHECK(second.calls == 1 && third.calls == 1);
    REQUIRE(world->DestroyLevel(level));
    CHECK(world->RequestLevelReload(level).Error() == ErrorCode::Destroyed);
    REQUIRE(world->Settle());
    CHECK(world->RequestLevelReload(level).Error() == ErrorCode::StaleHandle);
    REQUIRE(world->Shutdown());
}

} // namespace rocks::world_placed_net_actor_tests_file
