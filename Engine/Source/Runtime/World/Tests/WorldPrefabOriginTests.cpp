#include "WorldPlacedNetActorTestSupport.h"

#include <Base/InitializerList.h>
#include <World/PrefabOrigins.h>

// prefab으로 만든 Actor의 출처와 배치 번호 시험이다(Docs/Design/GameNetworking 6.59절): 원형의
// 번호, 지운 것과 더한 것, 딸린 것의 표시, 거절, 재생성, 미룬 편입, 할당 실패다. 원형에서 번호를
// 만드는 쪽은 Prefab 시험이 본다.
namespace rocks::world_prefab_origin_tests_file {

using namespace world_placed_net_actor_test;

namespace {

constexpr AssetId SomePrefab{Guid{0x5052464f00000000ull, 1}};
constexpr Guid SomePrefabInstance{0x5052464f00000000ull, 2};
constexpr uint32 SomeLayout = 0x1234;
constexpr uint32 SomeRootCount = 9;
// 시험 원형의 component는 base, 지운 것, mount, 지운 것, arm의 차례다.
constexpr uint16 NumberBase = 1;
constexpr uint16 NumberRemoved = 2;
constexpr uint16 NumberMount = 3;
constexpr uint16 NumberLastRemoved = 4;
constexpr uint16 NumberArm = 5;
constexpr uint32 TemplateComponents = 5;
constexpr usize MaxActors = 3;

// createOnClients를 끈 Actor다.
class ServerOnlyActor final : public Actor {
    ROCKS_NATIVE_TYPE(ServerOnlyActor, Actor, 0x3f0a51c27b6d4e88ull, 0x91c4d2e07a5b3f16ull)

public:
    explicit ServerOnlyActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().createOnClients = false;
    }
};

// 편입할 묶음 하나다. Build가 PlacedActor를 만들고 원형의 번호를 채운다.
struct PrefabBatch {
    explicit PrefabBatch(RosterScene& scene) noexcept : scene(scene) {
        prefab.prefab = SomePrefab;
        prefab.layout = SomeLayout;
        prefab.rootCount = SomeRootCount;
        prefab.instance = SomePrefabInstance;
    }

    // replicated[index]가 참이면 그 Actor의 복제를 켠다.
    bool Build(World& world, Span<const bool> replicated, bool serverOnly = false) noexcept {
        count = replicated.Size();
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return false;
        }

        auto context = permit.Value().CreateContext(scene.allocator);
        if (!context) {
            return false;
        }

        const TypeId type =
            serverOnly ? ObjectTypeIdOf<ServerOnlyActor>() : ObjectTypeIdOf<PlacedActor>();
        for (usize index = 0; index < count; ++index) {
            auto actor = context.Value()->Create<Actor>(type);
            ObjectHandle subobjects[MaxClassSubobjects];
            if (!actor || !context.Value()->CreateDeclaredSubobjects(
                              actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects))) {
                return false;
            }

            auto staged = context.Value()->GetForWrite<Actor>(actor.Value());
            if (!staged || (replicated[index] && !staged.Value()->SetReplicated(true))) {
                return false;
            }

            actors[index] = actor.Value();
        }

        if (!context.Value()->Commit(Span<const ObjectHandle>(actors, count),
                                     Span<RootRef<Object>>(held, count))) {
            return false;
        }

        partCount = 0;
        for (usize index = 0; index < count; ++index) {
            sources[index].root = static_cast<uint32>(index + 1);
            sources[index].componentCount = serverOnly ? 0 : TemplateComponents;
            sources[index].partCount = serverOnly ? 0 : TemplateComponents;
            if (serverOnly) {
                continue;
            }

            ObjectAccessScope scope(world.Access());
            owned[index] = PartsOf(world, actors[index]);
            parts[partCount++] = {NumberBase, owned[index].base};
            parts[partCount++] = {NumberRemoved, {}};
            parts[partCount++] = {NumberMount, owned[index].mount};
            parts[partCount++] = {NumberLastRemoved, {}};
            parts[partCount++] = {NumberArm, owned[index].arm};
        }

        return true;
    }

    Result<ActorAdoption> Adopt(World& world, ActorAdoptOptions options = {}) noexcept {
        Guid ids[MaxActors];
        ++round;
        for (usize index = 0; index < count; ++index) {
            ids[index] = Guid{0x4f524947494eull + round, index + 1};
        }

        ActorAdoptGroup group;
        group.actorCount = static_cast<uint32>(count);
        prefab.actors =
            Span<const PrefabAdoptActor>(sources, sourceCount != 0 ? sourceCount : count);
        prefab.parts = Span<const PrefabAdoptPart>(parts, partCount);
        options.entityIds = Span<const Guid>(ids, count);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.prefabParts = &prefab;
        return world.AdoptActors(Span<RootRef<Object>>(held, count), options);
    }

    RosterScene& scene;
    PrefabAdoption prefab;
    PrefabAdoptActor sources[MaxActors];
    PrefabAdoptPart parts[MaxActors * TemplateComponents];
    RootRef<Object> held[MaxActors];
    ObjectHandle actors[MaxActors];
    PlacedParts owned[MaxActors];
    usize count = 0;
    // 0이 아니면 sources의 수를 이것으로 넘긴다.
    usize sourceCount = 0;
    usize partCount = 0;
    uint64 round = 0;
};

constexpr bool OneReplicated[] = {true};
constexpr bool OneLocal[] = {false};
constexpr bool ReplicatedAndLocal[] = {true, false};

} // namespace

// 번호는 원형의 것이고 지운 자리는 비어 있다. 출처는 함께 만든 Actor가 나눠 갖는다.
TEST(PrefabOrigins_FollowTheTemplate) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    batch.prefab.levelInstance = SomeInstance;
    batch.prefab.customFrame = true;
    constexpr uint32 RemovedRoots[] = {0, 5};
    batch.prefab.removedRoots = RemovedRoots;
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    REQUIRE(batch.Adopt(*world));

    const PlacedParts& parts = batch.owned[0];
    CHECK(world->UsesPlacedIndices(batch.actors[0]));
    CHECK(world->GetPlacedIndex(parts.base) == NumberBase);
    CHECK(world->GetPlacedIndex(parts.mount) == NumberMount);
    CHECK(world->GetPlacedIndex(parts.arm) == NumberArm);
    CHECK(world->FindPlacedComponent(batch.actors[0], NumberMount) == parts.mount);
    CHECK(world->FindPlacedComponent(batch.actors[0], NumberRemoved).IsNull());
    // 명단의 부분과 같은 규칙이다. arm은 복제하지 않는다.
    const Span<const PlacedNetPart> saved = world->SavedNetParts(batch.actors[0]);
    REQUIRE(saved.Size() == 1);
    CHECK(saved[0].component == parts.mount && saved[0].placedIndex == NumberMount);
    CHECK(saved[0].ownFields && saved[0].type == ObjectTypeIdOf<PlacedMount>());
    // 자리가 저장된 것은 아니다.
    CHECK(!world->IsActorPlacedInNetLevel(batch.actors[0]));

    const PrefabActorOrigin* first = world->FindPrefabOrigin(batch.actors[0]);
    const PrefabActorOrigin* second = world->FindPrefabOrigin(batch.actors[1]);
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->root == 1 && second->root == 2);
    CHECK(first->componentCount == TemplateComponents);
    REQUIRE(first->removed.Size() == 2);
    CHECK(first->removed[0] == NumberRemoved && first->removed[1] == NumberLastRemoved);
    CHECK(!first->companion && second->companion);
    REQUIRE(first->instance != nullptr);
    CHECK(first->instance == second->instance);
    const PrefabInstanceOrigin& instance = *first->instance;
    CHECK(instance.prefab == SomePrefab && instance.layout == SomeLayout);
    CHECK(instance.rootCount == SomeRootCount && instance.instance == SomePrefabInstance);
    CHECK(instance.levelInstance == SomeInstance && instance.customFrame);
    REQUIRE(instance.removedRoots.Size() == 2);
    CHECK(instance.removedRoots[0] == 0 && instance.removedRoots[1] == 5);
    REQUIRE(instance.actors.Size() == 2);
    CHECK(instance.actors[0] == batch.actors[0] && instance.actors[1] == batch.actors[1]);

    // 하나가 없어져도 다른 것의 출처는 남는다.
    REQUIRE(world->DestroyActor(batch.actors[0]));
    REQUIRE(world->Settle());
    CHECK(world->FindPrefabOrigin(batch.actors[0]) == nullptr);
    CHECK(!world->UsesPlacedIndices(batch.actors[0]));
    CHECK(world->SavedNetParts(batch.actors[0]).IsEmpty());
    second = world->FindPrefabOrigin(batch.actors[1]);
    REQUIRE(second != nullptr);
    CHECK(second->instance->actors[0].IsNull());
    CHECK(second->instance->actors[1] == batch.actors[1]);
    REQUIRE(world->Shutdown());
}

// 목록에 없는 component와 실행 중에 더한 것은 번호가 없다. 원형에 자리가 없는 Actor도 출처는 있다.
TEST(PrefabOrigins_AddedPartsHaveNoNumber) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    // override가 더한 component와 루트다.
    batch.sources[0].partCount = TemplateComponents - 1;
    batch.sources[1] = PrefabAdoptActor{};
    batch.partCount = TemplateComponents - 1;
    REQUIRE(batch.Adopt(*world));
    CHECK(world->GetPlacedIndex(batch.owned[0].arm) == 0);
    CHECK(world->GetPlacedIndex(batch.owned[0].mount) == NumberMount);
    const PrefabActorOrigin* added = world->FindPrefabOrigin(batch.actors[1]);
    REQUIRE(added != nullptr);
    CHECK(added->root == NoPrefabRoot && added->componentCount == 0 && added->removed.IsEmpty());
    CHECK(world->UsesPlacedIndices(batch.actors[1]));
    CHECK(world->GetPlacedIndex(batch.owned[1].mount) == 0);
    CHECK(world->SavedNetParts(batch.actors[1]).IsEmpty());

    auto extra = world->AddComponent<PlacedMount>(batch.actors[0]);
    REQUIRE(extra);
    CHECK(world->GetPlacedIndex(extra.Value()) == 0);
    CHECK(world->SavedNetParts(batch.actors[0]).Size() == 1);
    REQUIRE(world->Shutdown());
}

// 출처를 적지 않는 World도 번호는 매긴다. 부분은 서버에서 받은 것만 갖는다.
TEST(PrefabOrigins_KeptOnlyWhenAsked) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool received : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(!received);
        REQUIRE(world);
        PrefabBatch batch(scene);
        REQUIRE(batch.Build(*world, OneReplicated));
        ActorAdoptOptions options;
        options.received = received;
        REQUIRE(batch.Adopt(*world, options));
        const ObjectHandle actor = batch.actors[0];
        CHECK(world->FindPrefabOrigin(actor) == nullptr);
        CHECK(world->UsesPlacedIndices(actor));
        CHECK(world->GetPlacedIndex(batch.owned[0].arm) == NumberArm);
        CHECK(world->SavedNetParts(actor).Size() == (received ? 1u : 0u));
        REQUIRE(world->DestroyActor(actor));
        REQUIRE(world->Settle());
        // 뒤에 켜도 앞의 것에는 생기지 않는다.
        PrefabBatch later(scene);
        REQUIRE(later.Build(*world, OneReplicated));
        REQUIRE(later.Adopt(*world, options));
        world->SetKeepsPrefabOrigins(true);
        CHECK(world->FindPrefabOrigin(later.actors[0]) == nullptr);
        REQUIRE(world->Shutdown());
    }
}

// 클래스로 만든 것과 prefab이 아닌 묶음에는 출처가 없고 번호는 클래스의 차례다.
TEST(PrefabOrigins_OnlyForPrefabs) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    auto spawned = world->SpawnActor<PlacedActor>();
    REQUIRE(spawned);
    CHECK(world->FindPrefabOrigin(spawned.Value()) == nullptr);
    CHECK(!world->UsesPlacedIndices(spawned.Value()));
    CHECK(world->FindPrefabOrigin(ObjectHandle{}) == nullptr);
    CHECK(!world->UsesPlacedIndices(ObjectHandle{}));
    RosterExpander expander{scene.allocator};
    expander.fromLevel = false;
    REQUIRE(expander.Adopt(*world, world->PersistentLevel(), 0));
    const ObjectHandle plain = world->FindActorByEntityId(Guid{0x4558504eull, 1});
    REQUIRE(!plain.IsNull());
    CHECK(world->FindPrefabOrigin(plain) == nullptr && !world->UsesPlacedIndices(plain));
    CHECK(world->GetPlacedIndex(PartsOf(*world, plain).arm) == ArmIndex);
    REQUIRE(world->Shutdown());
}

// 딸린 것이 될 수 있는 것은 편입할 때 복제가 꺼져 있고 createOnClients가 켜진 것이다. 한 번 켜면
// 꺼도 돌아오지 않는다.
TEST(PrefabOrigins_CompanionEndsWhenReplicationTurnsOn) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, OneLocal));
    REQUIRE(batch.Adopt(*world));
    const ObjectHandle actor = batch.actors[0];
    const auto companion = [&] { return world->FindPrefabOrigin(actor)->companion; };
    REQUIRE(world->FindPrefabOrigin(actor) != nullptr);
    CHECK(companion());
    // 이미 꺼진 것을 끄는 것은 켠 것이 아니다.
    REQUIRE(world->With<Actor>(actor,
                               [](Actor& value) noexcept { return value.SetReplicated(false); }));
    CHECK(companion());
    REQUIRE(
        world->With<Actor>(actor, [](Actor& value) noexcept { return value.SetReplicated(true); }));
    CHECK(!companion());
    REQUIRE(world->With<Actor>(actor,
                               [](Actor& value) noexcept { return value.SetReplicated(false); }));
    CHECK(!companion());

    auto token = RegisterNativeClass<ServerOnlyActor>(scene.types);
    REQUIRE(token);
    PrefabBatch hidden(scene);
    CHECK(hidden.Build(*world, OneLocal, true));
    hidden.round = batch.round;
    CHECK(hidden.Adopt(*world));
    const PrefabActorOrigin* origin = world->FindPrefabOrigin(hidden.actors[0]);
    CHECK(origin != nullptr && !origin->companion);
    CHECK(world->Shutdown());
    world.Reset();
    CHECK(scene.types.Unregister(token.Value()).IsOk());
}

// OnAwake가 켠 것도 켠 것이다. 표시는 편입할 때의 값으로 정한 뒤다.
TEST(PrefabOrigins_OnAwakeCanEndCompanion) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    // 켜져 있던 것은 끄고 꺼져 있던 것은 켠다.
    PlacedActor::SetHook(
        [](PlacedActor& actor, PlacedActor::Moment moment, void*) noexcept -> Result<void> {
            return moment == PlacedActor::Moment::Awake
                       ? actor.SetReplicated(!actor.Replication().enabled)
                       : Result<void>::Success();
        },
        nullptr);
    REQUIRE(batch.Adopt(*world));
    PlacedActor::SetHook(nullptr, nullptr);
    for (const ObjectHandle actor : {batch.actors[0], batch.actors[1]}) {
        const PrefabActorOrigin* origin = world->FindPrefabOrigin(actor);
        REQUIRE(origin != nullptr);
        CHECK(!origin->companion);
    }

    REQUIRE(world->Shutdown());
}

// 모양이 맞지 않는 번호는 거절하고 아무것도 남기지 않는다.
TEST(PrefabOrigins_RejectsBadParts) {
    using Break = void (*)(PrefabBatch& batch, ActorAdoptOptions& options) noexcept;
    constexpr Break Breaks[] = {
        // Actor의 수가 다르다.
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept { batch.sourceCount = 1; },
        // 부분이 모자라거나 남는다.
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept { --batch.partCount; },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept { --batch.sources[1].partCount; },
        // 0이거나 커지지 않거나 수를 넘는 번호다.
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept { batch.parts[0].placedIndex = 0; },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.parts[1].placedIndex = NumberBase;
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.sources[0].componentCount = NumberArm - 1;
        },
        // 다른 Actor의 것, Actor 자신, 같은 것을 두 번이다.
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.parts[0].component = batch.owned[1].base;
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.parts[0].component = batch.actors[0];
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.parts[1].component = batch.owned[0].base;
        },
        // 원형에 없는 루트다. 지운 루트의 번호는 커지고, 만든 것일 수 없다.
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            batch.sources[0].root = SomeRootCount;
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            static constexpr uint32 Outside[] = {SomeRootCount};
            batch.prefab.removedRoots = Outside;
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            static constexpr uint32 Repeated[] = {4, 4};
            batch.prefab.removedRoots = Repeated;
        },
        [](PrefabBatch& batch, ActorAdoptOptions&) noexcept {
            static constexpr uint32 Made[] = {2};
            batch.prefab.removedRoots = Made;
        },
        // 미룬 것은 레벨의 것일 수 없다.
        [](PrefabBatch&, ActorAdoptOptions& options) noexcept {
            options.deferred = true;
            options.fromLevel = true;
        },
    };
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    const WorldStats before = world->Stats();
    for (const Break spoil : Breaks) {
        PrefabBatch batch(scene);
        REQUIRE(batch.Build(*world, ReplicatedAndLocal));
        ActorAdoptOptions options;
        spoil(batch, options);
        CHECK(batch.Adopt(*world, options).Error() == ErrorCode::InvalidArgument);
        const WorldStats after = world->Stats();
        CHECK(after.actors == before.actors && after.components == before.components);
        CHECK(world->FindPrefabOrigin(batch.actors[0]) == nullptr);
        CHECK(world->GetPlacedIndex(batch.owned[0].base) == 0);
    }

    REQUIRE(world->Shutdown());
}

// 명단이 있는 레벨의 것은 명단이 번호를 정한다. 명단이 없으면 받는다.
TEST(PrefabOrigins_RosterLevelsNumberTheirOwn) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool keyed : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        world->SetKeepsPrefabOrigins(true);
        auto level = scene.Adopt(*world, keyed ? RosterScene::MapOptions() : LevelAdoptOptions{});
        REQUIRE(level);
        CHECK(world->GetLevelRosterState(level.Value()).kept == keyed);
        PrefabBatch batch(scene);
        REQUIRE(batch.Build(*world, OneReplicated));
        ActorAdoptOptions options;
        options.level = level.Value();
        options.fromLevel = true;
        auto adopted = batch.Adopt(*world, options);
        CHECK(adopted.IsOk() == !keyed);
        CHECK((world->FindPrefabOrigin(batch.actors[0]) != nullptr) == !keyed);
        REQUIRE(world->NotifyLevelAdoptionFinished(level.Value()));
        REQUIRE(world->Shutdown());
    }
}

// 미룬 것은 FinishSpawning까지 hook도 알림도 없다. 끝내지 않고 없앨 수 있다.
TEST(PrefabOrigins_DeferredWaitsForFinish) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    REQUIRE(world->BeginPlay());
    RosterLog log;
    REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
    PlacedActor::SetHook(&RosterLog::OnMoment, &log);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    ActorAdoptOptions options;
    options.deferred = true;
    REQUIRE(batch.Adopt(*world, options));
    REQUIRE(world->Tick(RosterStep));
    REQUIRE(world->Tick(RosterStep));
    CHECK(log.count == 0);
    const ObjectHandle finished = batch.actors[0];
    const ObjectHandle dropped = batch.actors[1];
    CHECK(world->GetActorState(finished).Value() == ActorState::Constructed);
    CHECK(!world->IsActorAnnounced(finished));
    // 값은 그 앞에도 읽고 쓴다. 붙은 것도 이어져 있다.
    REQUIRE(world->FindPrefabOrigin(finished) != nullptr);
    CHECK(world->GetPlacedIndex(batch.owned[0].arm) == NumberArm);
    auto attached = world->With<SceneComponent>(batch.owned[0].mount, [&](SceneComponent& value) {
        return value.Parent() == batch.owned[0].base;
    });
    CHECK(attached && attached.Value());

    REQUIRE(world->DestroyActor(dropped));
    REQUIRE(world->Settle());
    CHECK(world->FindPrefabOrigin(finished)->instance->actors[1].IsNull());
    for (usize index = 0; index < log.count; ++index) {
        CHECK(log.events[index].kind != RosterEvent::Kind::Awake);
        CHECK(log.events[index].notice != ActorNoticeKind::Starting);
    }

    REQUIRE(world->FinishSpawning(finished));
    CHECK(world->FinishSpawning(finished).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world->Tick(RosterStep));
    CHECK(world->GetActorState(finished).Value() == ActorState::Playing);
    CHECK(log.Count(ActorNoticeKind::Starting, finished) == 1);
    const usize awake = log.First([&](const RosterEvent& event) {
        return event.kind == RosterEvent::Kind::Awake && event.actor == finished;
    });
    CHECK(awake < log.count);
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
    REQUIRE(world->Shutdown());
}

// 미룬 채 World가 닫혀도 남는 것이 없다.
TEST(PrefabOrigins_DeferredSurvivesShutdown) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    ActorAdoptOptions options;
    options.deferred = true;
    REQUIRE(batch.Adopt(*world, options));
    REQUIRE(world->Shutdown());
}

// 재생성은 출처와 번호와 부분을 새 Actor로 옮긴다. 한 번 버려도 다음 것이 잇는다.
TEST(PrefabOrigins_FollowRegeneration) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool losesMount : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPrefabOrigins(true);
        PrefabBatch batch(scene);
        REQUIRE(batch.Build(*world, ReplicatedAndLocal));
        REQUIRE(batch.Adopt(*world));
        const ObjectHandle old = batch.actors[0];
        const ObjectHandle other = batch.actors[1];
        const PlacedParts parts = batch.owned[0];
        const PrefabInstanceOrigin& instance = *world->FindPrefabOrigin(other)->instance;
        ActorRegenerationRecord record(scene.allocator);
        REQUIRE(world->CaptureActorRegeneration(old, record));
        REQUIRE(world->EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
        CHECK(instance.actors[0].IsNull());
        CHECK(world->FindPrefabOrigin(old) == nullptr);

        auto dropped = world->SpawnActorForRegeneration(record.type, record);
        REQUIRE(dropped);
        CHECK(instance.actors[0] == dropped.Value());
        const ObjectHandle droppedActor = dropped.Value();
        REQUIRE(world->EndActorsForRegeneration(Span<const ObjectHandle>(&droppedActor, 1)));
        CHECK(instance.actors[0].IsNull());
        auto fresh = world->SpawnActorForRegeneration(record.type, record);
        REQUIRE(fresh);
        CHECK(instance.actors[0] == fresh.Value());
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
        CHECK(world->UsesPlacedIndices(fresh.Value()));
        CHECK(world->GetPlacedIndex(freshParts.base) == NumberBase);
        CHECK(world->GetPlacedIndex(freshParts.arm) == NumberArm);
        CHECK(world->GetPlacedIndex(freshParts.mount) == (losesMount ? 0 : NumberMount));
        const PrefabActorOrigin* origin = world->FindPrefabOrigin(fresh.Value());
        REQUIRE(origin != nullptr);
        CHECK(origin->instance == &instance && origin->root == 1);
        CHECK(origin->removed.Size() == 2 && !origin->companion);
        const Span<const PlacedNetPart> saved = world->SavedNetParts(fresh.Value());
        REQUIRE(saved.Size() == 1);
        CHECK(saved[0].component == (losesMount ? ObjectHandle{} : freshParts.mount));
        // 다른 Actor의 것은 그대로다.
        CHECK(world->SavedNetParts(other)[0].component == batch.owned[1].mount);
        REQUIRE(world->Shutdown());
    }
}

// component만 다시 만들어도 번호와 부분을 새 component가 잇고, 출처와 다른 component는 그대로다.
TEST(PrefabOrigins_FollowComponentRegeneration) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    PrefabBatch batch(scene);
    REQUIRE(batch.Build(*world, ReplicatedAndLocal));
    REQUIRE(batch.Adopt(*world));
    const ObjectHandle actor = batch.actors[0];
    const PrefabActorOrigin* origin = world->FindPrefabOrigin(actor);
    REQUIRE(origin != nullptr);
    const PrefabInstanceOrigin* instance = origin->instance;
    ObjectHandle mount = batch.owned[0].mount;
    for (uint32 round = 0; round < 3; ++round) {
        const ObjectHandle fresh = RegenerateComponent(scene, *world, mount);
        REQUIRE(!fresh.IsNull());
        CHECK(fresh != mount);
        CHECK(world->GetPlacedIndex(mount) == 0);
        CHECK(world->GetPlacedIndex(fresh) == NumberMount);
        CHECK(world->FindPlacedComponent(actor, NumberMount) == fresh);
        const Span<const PlacedNetPart> saved = world->SavedNetParts(actor);
        REQUIRE(saved.Size() == 1);
        CHECK(saved[0].component == fresh && saved[0].placedIndex == NumberMount);
        mount = fresh;
    }

    // 부분이 아닌 것도 번호를 잇는다.
    const ObjectHandle arm = RegenerateComponent(scene, *world, batch.owned[0].arm);
    REQUIRE(!arm.IsNull());
    CHECK(world->GetPlacedIndex(arm) == NumberArm);
    CHECK(world->GetPlacedIndex(batch.owned[0].base) == NumberBase);
    CHECK(world->FindPrefabOrigin(actor) == origin && origin->instance == instance);
    CHECK(origin->removed.Size() == 2);
    CHECK(world->SavedNetParts(batch.actors[1])[0].component == batch.owned[1].mount);
    REQUIRE(world->Shutdown());
}

// 미룬 Actor가 있는 레벨을 내리면 함께 없어진다. 내린 뒤에는 끝낼 수 없고, 다른 레벨의 것은 남는다.
TEST(PrefabOrigins_DeferredLeavesWithItsLevel) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    REQUIRE(world->BeginPlay());
    auto level = world->CreateLevel("Leaving");
    REQUIRE(level);
    RosterLog log;
    REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
    PlacedActor::SetHook(&RosterLog::OnMoment, &log);
    PrefabBatch leaving(scene);
    REQUIRE(leaving.Build(*world, ReplicatedAndLocal));
    ActorAdoptOptions options;
    options.level = level.Value();
    options.deferred = true;
    REQUIRE(leaving.Adopt(*world, options));
    PrefabBatch staying(scene);
    staying.round = leaving.round;
    REQUIRE(staying.Build(*world, OneReplicated));
    options.level = {};
    REQUIRE(staying.Adopt(*world, options));

    REQUIRE(world->DestroyLevel(level.Value()));
    CHECK(!world->FinishSpawning(leaving.actors[0]));
    REQUIRE(world->Settle());
    for (const ObjectHandle actor : {leaving.actors[0], leaving.actors[1]}) {
        CHECK(!world->GetActorState(actor));
        CHECK(world->FindPrefabOrigin(actor) == nullptr);
        CHECK(!world->FinishSpawning(actor));
    }

    for (usize index = 0; index < log.count; ++index) {
        CHECK(log.events[index].kind != RosterEvent::Kind::Awake);
        CHECK(log.events[index].notice != ActorNoticeKind::Starting);
    }

    CHECK(world->FindPrefabOrigin(staying.actors[0]) != nullptr);
    REQUIRE(world->FinishSpawning(staying.actors[0]));
    REQUIRE(world->Tick(RosterStep));
    CHECK(world->GetActorState(staying.actors[0]).Value() == ActorState::Playing);
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
    REQUIRE(world->Shutdown());
}

// 만들고 없애기를 되풀이해도 기록이 쌓이지 않는다.
TEST(PrefabOrigins_RepeatedSpawnsKeepNothing) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    REQUIRE(world->BeginPlay());
    constexpr uint32 Rounds = 32;
    constexpr uint32 RemovedRoots[] = {0, 5};
    uint64 before = 0;
    PrefabBatch batch(scene);
    batch.prefab.removedRoots = RemovedRoots;
    // 앞의 Rounds번은 표와 풀이 자리를 잡는 동안이다.
    for (uint32 round = 0; round < 2 * Rounds; ++round) {
        if (round == Rounds) {
            before = scene.allocator.Stats().liveAllocations;
        }

        REQUIRE(batch.Build(*world, ReplicatedAndLocal));
        REQUIRE(batch.Adopt(*world));
        REQUIRE(world->DestroyActor(batch.actors[round % 2]));
        REQUIRE(world->DestroyActor(batch.actors[1 - round % 2]));
        world->RequestFullCollection();
        for (uint32 tick = 0; tick < 4; ++tick) {
            REQUIRE(world->Tick(RosterStep));
        }
    }

    // 한 번에 하나라도 남으면 Rounds만큼 는다.
    CHECK(scene.allocator.Stats().liveAllocations < before + Rounds);
    REQUIRE(world->Shutdown());
}

// 어느 할당이 실패해도 편입 전으로 돌아가고, 다시 하면 된다.
TEST(PrefabOrigins_EveryAllocationFailure) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPrefabOrigins(true);
    const WorldStats before = world->Stats();
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < 400 && !succeeded; ++attempt) {
        PrefabBatch batch(scene);
        constexpr uint32 RemovedRoots[] = {5};
        batch.prefab.removedRoots = RemovedRoots;
        REQUIRE(batch.Build(*world, ReplicatedAndLocal));
        scene.failing.FailOnAttempt(attempt);
        auto adopted = batch.Adopt(*world);
        const bool reached = scene.failing.Attempts() >= attempt;
        scene.failing.DisableFailure();
        if (!adopted) {
            ++failures;
            CHECK(adopted.Error() == ErrorCode::OutOfMemory);
            const WorldStats after = world->Stats();
            CHECK(after.actors == before.actors && after.components == before.components);
            CHECK(world->FindPrefabOrigin(batch.actors[0]) == nullptr);
            continue;
        }

        // hook은 실패할 수 없으므로 편입했으면 출처가 모두 있다.
        for (const ObjectHandle actor : {batch.actors[0], batch.actors[1]}) {
            const PrefabActorOrigin* origin = world->FindPrefabOrigin(actor);
            REQUIRE(origin != nullptr);
            CHECK(origin->removed.Size() == 2);
            CHECK(world->SavedNetParts(actor).Size() == 1);
            CHECK(origin->instance->removedRoots.Size() == 1);
        }

        succeeded = !reached;
        for (const ObjectHandle actor : {batch.actors[0], batch.actors[1]}) {
            REQUIRE(world->DestroyActor(actor));
        }

        REQUIRE(world->Settle());
    }

    CHECK(succeeded && failures > 4);
    REQUIRE(world->Shutdown());
}

} // namespace rocks::world_prefab_origin_tests_file
