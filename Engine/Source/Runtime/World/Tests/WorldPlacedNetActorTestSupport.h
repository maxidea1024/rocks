#pragma once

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
#include <stdio.h>

// 레벨에 놓인 Actor의 명단 시험이 함께 쓰는 장면이다(WorldPlacedNetActorTests.cpp,
// WorldPlacedNetActorEdgeTests.cpp).
namespace rocks::world_placed_net_actor_test {

using test::NFailAllocator;
using world_fixture::FlaggedArmActor;
using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_fixture::PrefabOverridePoint;
using world_fixture::PrefabOverrideTag;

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
    // 서버에서 받는 것인지와, 서버가 옮기는 것인지다.
    bool received = false;
    bool moved = false;
    bool announced = false;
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
        event.received = world.IsActorHeldByServer(actor);
        event.moved = world.IsActorMovedByServer(actor);
        event.announced = world.IsActorAnnounced(actor);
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

    Result<void> ApplySavedChildValues(ConstructionContext&,
                                       const SavedChildActor&) noexcept override {
        return Result<void>::Success();
    }

    void OnChildActorArriving(World&, const SavedChildActor&) noexcept override {
    }

    void OnChildActorEnded(const Guid&, bool) noexcept override {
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

inline PlacedParts PartsOf(World& world, ObjectHandle actor) noexcept {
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

// World와 WorldTestFixtures의 타입을 등록한다.
bool RegisterRosterTypes(ModuleRegistration& modules) noexcept;

struct RosterScene {
    RosterScene() noexcept
        : failing(allocator), types(allocator), modules(types, allocator), bytes(allocator) {
        ready = RegisterRosterTypes(modules) && Author();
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

inline bool MovedByServer(World& world, ObjectHandle component) noexcept {
    auto moved = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.IsMovedByServer(); });
    CHECK(moved);
    return moved && moved.Value();
}

inline bool IsBefore(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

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
        options.fromLevel = fromLevel;
        options.entityIds = Span<const Guid>(&local, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        return world.AdoptActors(Span<RootRef<Object>>(&held, 1), options).IsOk();
    }

    Allocator& allocator;
    // 이보다 앞의 배치는 만들지 않는다.
    uint32 skipBelow = 0;
    // 거짓이면 실행 중에 prefab으로 만든 것처럼 넣는다.
    bool fromLevel = true;
    // World에 넣은 뒤 hook이 실패한 것으로 알리는 수다.
    uint32 reportedFailures = 0;
    ErrorCode error = ErrorCode::None;
};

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

// component 하나만 다시 만든다. 실패하면 null이다.
inline ObjectHandle RegenerateComponent(RosterScene& scene, World& world,
                                        ObjectHandle old) noexcept {
    ComponentRegenerationRecord record(scene.allocator);
    if (!world.CaptureComponentRegeneration(old, record) ||
        !world.EndComponentsForRegeneration(Span<const ObjectHandle>(&old, 1))) {
        return {};
    }

    auto fresh = world.AddComponentForRegeneration(record.actor, record.type, record);
    if (!fresh) {
        return {};
    }

    RosterRemap remap;
    remap.Add(old, fresh.Value());
    return world.RestoreComponentRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap) &&
                   world.RemapRegeneratedHandles(&RosterRemap::Map, &remap) &&
                   world.FinishComponentRegeneration(fresh.Value())
               ? fresh.Value()
               : ObjectHandle{};
}

} // namespace rocks::world_placed_net_actor_test
