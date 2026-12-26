#include "WorldPlacedNetActorTestSupport.h"

#include <World/Private/LevelGraphTestAccess.h>

// 레벨에 놓인 Actor의 명단이 다른 일과 겹칠 때의 시험이다(Docs/Design/EngineRuntime 44.16절, 게임
// 네트워킹 6.50·6.53절): OnAwake가 켠 복제, 편입 도중에 바뀐 설정, 건너뛴 객체, 알림 안에서 없앤
// Level, 클라이언트의 재생성, 복제를 끊고 없앤 Actor, 배치 묶음의 되돌림이다.
namespace rocks::world_placed_net_actor_edge_tests_file {

using namespace world_placed_net_actor_test;

namespace {

constexpr double LevelOffset = 1000.0;
constexpr usize ExpandedCount = 3;

// entity의 Actor가 깨어날 때 한 번 하는 일이다.
struct AwakeAction {
    using Act = Result<void> (*)(World& world, PlacedActor& actor) noexcept;

    static Result<void> OnMoment(PlacedActor& actor, PlacedActor::Moment moment,
                                 void* user) noexcept {
        auto& self = *static_cast<AwakeAction*>(user);
        World& world = actor.GetWorld();
        if (moment != PlacedActor::Moment::Awake ||
            world.GetEntityId(actor.Handle()) != self.entity) {
            return Result<void>::Success();
        }

        self.actor = actor.Handle();
        return self.act(world, actor);
    }

    Guid entity;
    Act act = nullptr;
    ObjectHandle actor;
};

// 배치 ExpandedCount개를 펼치며 레벨을 다 올린다. 실패하면 null이다.
ObjectHandle OpenExpanded(RosterScene& scene, World& world, RosterExpander& expander,
                          LevelAdoptOptions options = RosterScene::MapOptions()) noexcept {
    LevelPlacementHooks hooks;
    hooks.spawn = &RosterExpander::Spawn;
    hooks.user = &expander;
    const TypeId type = GeneratedType<PrefabOverridePoint>::Id();
    auto level = world.BindLevelPlacementHooks(type, hooks)
                     ? scene.Adopt(world, Move(options))
                     : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    Array<InstancedStruct<>> placements(scene.allocator);
    bool opened = level.IsOk();
    for (usize index = 0; index < ExpandedCount && opened; ++index) {
        InstancedStruct<> element;
        opened = element.Emplace<PrefabOverridePoint>(scene.types, scene.allocator).IsOk() &&
                 placements.TryPushBack(Move(element)).IsOk();
    }

    opened = opened && world.SetLevelPlacements(level.Value(), Move(placements)).IsOk() &&
             world.SpawnLevelPlacements(level.Value()).IsOk() &&
             world.NotifyLevelAdoptionFinished(level.Value()).IsOk();
    CHECK(world.UnbindLevelPlacementHooks(type));
    CHECK(opened);
    return opened ? level.Value() : ObjectHandle{};
}

// actor를 다시 만든다. 실패하면 null이다.
ObjectHandle Regenerate(RosterScene& scene, World& world, ObjectHandle old) noexcept {
    const PlacedParts parts = PartsOf(world, old);
    ActorRegenerationRecord record(scene.allocator);
    if (!world.CaptureActorRegeneration(old, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1))) {
        return {};
    }

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    const PlacedParts freshParts = PartsOf(world, fresh.Value());
    RosterRemap remap;
    remap.Add(old, fresh.Value());
    remap.Add(parts.base, freshParts.base);
    remap.Add(parts.arm, freshParts.arm);
    remap.Add(parts.mount, freshParts.mount);
    return world.RestoreActorRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap) &&
                   world.RemapRegeneratedHandles(&RosterRemap::Map, &remap) &&
                   world.FinishSpawning(fresh.Value())
               ? fresh.Value()
               : ObjectHandle{};
}

// component 하나만 다시 만든다. 실패하면 null이다.
ObjectHandle RegenerateComponent(RosterScene& scene, World& world, ObjectHandle old) noexcept {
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

Result<void> SetReplicated(World& world, ObjectHandle actor, bool replicated) noexcept {
    return world.With<Actor>(
        actor, [replicated](Actor& value) noexcept { return value.SetReplicated(replicated); });
}

Result<void> StopReplication(World& world, ObjectHandle actor, bool keepOnClients) noexcept {
    return world.With<Actor>(actor, [keepOnClients](Actor& value) noexcept {
        return value.StopReplication(keepOnClients);
    });
}

} // namespace

// OnAwake가 복제를 켠 레벨의 Actor는 시작하기 전에 없어져도 끝을 알린다. 클라이언트에는 레벨이 준
// 같은 Actor가 있다. 명단이 없는 World와 실행 중에 만든 Actor는 시작부터 알린다.
TEST(PlacedNetActors_AnnouncesActorsReplicatedByOnAwake) {
    enum class End : uint8 {
        Destroy,
        StopAndDestroy,
        FailAwake
    };
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const End end : {End::Destroy, End::StopAndDestroy, End::FailAwake}) {
        for (const bool keeps : {true, false}) {
            UniquePtr<World> world = scene.MakeWorld(true);
            REQUIRE(world);
            world->SetKeepsPlacedNetActors(keeps);
            RosterLog log;
            REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
            AwakeAction action;
            action.entity = scene.entities[MemberLocal];
            action.act = end == End::FailAwake ? +[](World&, PlacedActor& actor) noexcept {
                CHECK(actor.SetReplicated(true));
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            } : +[](World&, PlacedActor& actor) noexcept { return actor.SetReplicated(true); };
            PlacedActor::SetHook(&AwakeAction::OnMoment, &action);
            const ObjectHandle level = scene.Open(*world);
            PlacedActor::SetHook(nullptr, nullptr);
            REQUIRE(!level.IsNull() && !action.actor.IsNull());
            const ObjectHandle local = action.actor;
            const usize heard = keeps ? 1 : 0;
            CHECK(world->FindPlacedNetActor(level, action.entity) == nullptr);
            CHECK(log.Count(ActorNoticeKind::ReplicationChanged, local) == heard);
            if (end != End::FailAwake) {
                CHECK(world->IsActorAnnounced(local) == keeps);
                CHECK(!world->IsActorStartAnnounced(local));
            }

            if (end == End::StopAndDestroy) {
                REQUIRE(StopReplication(*world, local, true));
                CHECK(log.Count(ActorNoticeKind::ReplicationStopped, local) == heard);
            }

            if (end != End::FailAwake) {
                REQUIRE(world->DestroyActor(local));
            }

            REQUIRE(world->Settle());
            CHECK(log.Count(ActorNoticeKind::Ending, local) == heard);
            CHECK(log.Count(ActorNoticeKind::Placed, local) == 0);

            SpawnParams params;
            params.level = level;
            auto spawned = world->SpawnActor<PlacedActor>(params);
            REQUIRE(spawned && SetReplicated(*world, spawned.Value(), true));
            CHECK(!world->IsActorAnnounced(spawned.Value()));
            REQUIRE(world->DestroyActor(spawned.Value()));
            REQUIRE(world->Settle());
            CHECK(log.Count(ActorNoticeKind::ReplicationChanged, spawned.Value()) == 0);
            CHECK(log.Count(ActorNoticeKind::Ending, spawned.Value()) == 0);
            REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
            REQUIRE(world->Shutdown());
        }
    }
}

// 명단을 적을지는 레벨 본문에서 정한다. 편입 도중에 바꿔도 일부만 든 명단이 생기지 않는다.
TEST(PlacedNetActors_ExpandedPlacementsFollowTheBody) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool keeps : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(keeps);
        AwakeAction action;
        action.entity = scene.entities[MemberLocal];
        action.act = keeps ? +[](World& target, PlacedActor&) noexcept {
            target.SetKeepsPlacedNetActors(false);
            return Result<void>::Success();
        } : +[](World& target, PlacedActor&) noexcept {
            target.SetKeepsPlacedNetActors(true);
            return Result<void>::Success();
        };
        PlacedActor::SetHook(&AwakeAction::OnMoment, &action);
        RosterExpander expander{scene.allocator};
        const ObjectHandle level = OpenExpanded(scene, *world, expander);
        PlacedActor::SetHook(nullptr, nullptr);
        REQUIRE(!level.IsNull() && !action.actor.IsNull());
        const LevelRosterState state = world->GetLevelRosterState(level);
        CHECK(state.kept == keeps && state.IsComplete() == keeps);
        CHECK(world->PlacedNetActors(level).Size() == (keeps ? 2 + ExpandedCount : 0));
        REQUIRE(world->Shutdown());
    }
}

// 모르는 타입이라 비어 온 원소의 수를 적는다. 상대도 같을 수 있으므로 명단은 온전하다.
TEST(PlacedNetActors_CountsSkippedObjects) {
    using Access = detail::LevelGraphTestAccess;
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    auto root = scene.Load(*world);
    REQUIRE(root);
    const ObjectHandle level = root.Value().Handle();
    auto actor = world->With<Level>(level, [](Level& value) noexcept { return value.Actors()[0]; });
    REQUIRE(actor);
    REQUIRE(Access::AppendComponent(*world, actor.Value(), ObjectHandle{}));
    REQUIRE(Access::AppendActor(*world, level, ObjectHandle{}));
    REQUIRE(Access::AppendActor(*world, level, ObjectHandle{}));
    REQUIRE(world->AdoptLevel(Move(root.Value()), RosterScene::MapOptions()));
    REQUIRE(world->NotifyLevelAdoptionFinished(level));
    const LevelRosterState state = world->GetLevelRosterState(level);
    CHECK(state.skippedObjects == 3 && state.IsComplete());
    CHECK(world->PlacedNetActors(level).Size() == 2);
    REQUIRE(world->Shutdown());
}

// 복제를 끈 채 놓인 Actor도 복제하는 component의 저장된 구성을 답한다. 명단에는 없고 클라이언트가
// 붙들지도 않는다.
TEST(PlacedNetActors_KeepsTheCompositionOfDormantActors) {
    using Access = detail::LevelGraphTestAccess;
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool authority : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(authority);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(authority);
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        const ObjectHandle local = scene.Find(*world, MemberLocal);
        const PlacedParts parts = PartsOf(*world, local);
        CHECK(world->PlacedNetActors(level).Size() == 2);
        CHECK(world->PlacedNetParts(level).Size() == 3); // mount 둘과 표지를 켠 arm
        CHECK(!world->IsPlacedNetActor(local) && world->IsActorPlacedInNetLevel(local));
        CHECK(!world->IsComponentReceived(parts.mount));
        const PlacedNetActor* saved = world->FindSavedNetActor(local);
        REQUIRE(saved != nullptr);
        CHECK(saved->entity == scene.entities[MemberLocal]);
        CHECK(saved->componentCount == DeclaredComponents);
        const PlacedNetActor* plain = world->FindSavedNetActor(scene.Find(*world, MemberPlain));
        REQUIRE(plain != nullptr);
        CHECK(plain == world->FindPlacedNetActor(level, scene.entities[MemberPlain]));
        CHECK(plain->componentTypes == saved->componentTypes);
        CHECK(world->SavedNetParts(scene.Find(*world, MemberFlagged)).Size() == 2);
        REQUIRE(world->SavedNetParts(local).Size() == 1);
        CHECK(world->SavedNetParts(local)[0].component == parts.mount);
        CHECK(world->SavedNetParts(local)[0].placedIndex == MountIndex);
        CHECK(world->SavedNetParts(local)[0].ownFields);

        // 다시 만들면 새 것을 가리키고, 없애도 구성은 남는다.
        const ObjectHandle fresh = Regenerate(scene, *world, local);
        REQUIRE(!fresh.IsNull());
        const ObjectHandle mount = PartsOf(*world, fresh).mount;
        REQUIRE(world->SavedNetParts(fresh).Size() == 1);
        CHECK(mount != parts.mount && world->SavedNetParts(fresh)[0].component == mount);
        REQUIRE(world->DestroyComponent(mount));
        REQUIRE(world->Settle());
        CHECK(world->SavedNetParts(fresh).Size() == 1);
        CHECK(world->FindPlacedComponent(fresh, MountIndex).IsNull());

        // 실행 중에 만든 것은 구성이 없다.
        SpawnParams params;
        params.level = level;
        auto spawned = world->SpawnActor<PlacedActor>(params);
        REQUIRE(spawned);
        CHECK(!world->IsActorPlacedInNetLevel(spawned.Value()));
        CHECK(world->FindSavedNetActor(spawned.Value()) == nullptr);
        CHECK(world->SavedNetParts(spawned.Value()).IsEmpty());
        REQUIRE(world->Shutdown());
    }

    // 명단을 적지 않으면 없다. 건너뛴 component가 있으면 복제하는 것이 없어도 적는다.
    for (const bool skips : {false, true}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(skips);
        auto root = scene.Load(*world);
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        auto bare = world->With<Level>(
            level, [](Level& value) noexcept { return value.Actors()[MemberLocal]; });
        REQUIRE(bare);
        if (skips) {
            REQUIRE(Access::AppendComponent(*world, bare.Value(), ObjectHandle{}));
        }

        REQUIRE(world->AdoptLevel(Move(root.Value()), RosterScene::MapOptions()));
        REQUIRE(world->NotifyLevelAdoptionFinished(level));
        const ObjectHandle local = scene.Find(*world, MemberLocal);
        CHECK(world->IsActorPlacedInNetLevel(local) == skips);
        CHECK((world->FindSavedNetActor(local) != nullptr) == skips);
        REQUIRE(world->Shutdown());
    }
}

// Placed는 레벨 listener의 Adopted보다 앞이다. 받은 쪽은 그 Level을 없애지 못한다. 없애면
// listener가 온 적도 간 적도 모른다.
TEST(PlacedNetActors_AreAnnouncedBeforeLevelListeners) {
    struct Order {
        static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
            auto& self = *static_cast<Order*>(context);
            if (notice.kind != ActorNoticeKind::Placed) {
                return;
            }

            ++self.placed;
            CHECK(self.adopted == 0);
            auto level = world.GetActorLevel(notice.actor);
            REQUIRE(level);
            CHECK(world.DestroyLevel(level.Value()).Error() == ErrorCode::Busy);
        }

        static void OnLevel(void* owner, World&, ObjectHandle, LevelChange change) noexcept {
            auto& self = *static_cast<Order*>(owner);
            self.adopted += change == LevelChange::Adopted ? 1u : 0u;
            self.removed += change == LevelChange::Removing ? 1u : 0u;
        }

        uint32 placed = 0;
        uint32 adopted = 0;
        uint32 removed = 0;
    };
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    Order order;
    REQUIRE(world->AddActorObserver(&Order::Hear, &order));
    REQUIRE(world->AddLevelListener(&Order::OnLevel, &order));
    auto level = scene.Adopt(*world);
    REQUIRE(level);
    CHECK((order.placed == 2 && order.adopted == 1 && order.removed == 0));
    // 알림이 끝나면 없앨 수 있다.
    REQUIRE(world->DestroyLevel(level.Value()));
    CHECK(order.removed == 1);
    REQUIRE(world->Settle());
    CHECK(!world->HasLevel(level.Value()));
    REQUIRE(world->RemoveLevelListener(&Order::OnLevel, &order));
    REQUIRE(world->RemoveActorObserver(&Order::Hear, &order));
    REQUIRE(world->Shutdown());
}

// 클라이언트에서 Actor나 component를 다시 만들어도 서버가 정하는 것으로 남는다.
TEST(PlacedNetActors_ClientRegenerationStaysHeld) {
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const bool wholeActor : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(false);
        REQUIRE(world);
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        const ObjectHandle old = scene.Find(*world, MemberFlagged);
        const PlacedParts parts = PartsOf(*world, old);
        CHECK(world->IsComponentReceived(parts.arm) && MovedByServer(*world, parts.arm));
        ObjectHandle actor = old;
        ObjectHandle arm;
        if (wholeActor) {
            actor = Regenerate(scene, *world, old);
            REQUIRE(!actor.IsNull());
            arm = PartsOf(*world, actor).arm;
        } else {
            arm = RegenerateComponent(scene, *world, parts.arm);
        }

        REQUIRE(!arm.IsNull() && arm != parts.arm);
        const PlacedParts now = PartsOf(*world, actor);
        CHECK(world->IsActorHeldByServer(actor));
        CHECK(world->GetPlacedIndex(arm) == ArmIndex);
        CHECK(world->IsComponentReceived(arm) && MovedByServer(*world, arm));
        CHECK(world->IsComponentReceived(now.mount) && !MovedByServer(*world, now.mount));
        CHECK(!world->IsComponentReceived(now.base) && !MovedByServer(*world, now.base));
        const PlacedNetActor* place =
            world->FindPlacedNetActor(level, scene.entities[MemberFlagged]);
        REQUIRE(place != nullptr);
        CHECK(place->actor == actor);
        CHECK(world->PlacedNetParts(level)[place->firstPart].component == arm);
        REQUIRE(world->Shutdown());
    }
}

// 시작하기 전에 다시 만든 Actor도 끝을 알린다.
TEST(PlacedNetActors_RegeneratedBeforeTheStartStaysAnnounced) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    REQUIRE(!scene.Open(*world).IsNull());
    RosterLog log;
    REQUIRE(world->AddActorObserver(&RosterLog::Hear, &log));
    const ObjectHandle old = scene.Find(*world, MemberFlagged);
    const ObjectHandle fresh = Regenerate(scene, *world, old);
    REQUIRE(!fresh.IsNull());
    CHECK(log.Count(ActorNoticeKind::Ending, old) == 1);
    CHECK(world->IsActorAnnounced(fresh) && !world->IsActorStartAnnounced(fresh));
    REQUIRE(world->DestroyActor(fresh));
    REQUIRE(world->Settle());
    CHECK(log.Count(ActorNoticeKind::Ending, fresh) == 1);
    CHECK(log.Count(ActorNoticeKind::Placed) == 0);
    REQUIRE(world->RemoveActorObserver(&RosterLog::Hear, &log));
    REQUIRE(world->Shutdown());
}

// 복제를 남기고 끊은 뒤에 없앤 Actor는 파괴와 가려진다. 클라이언트의 것은 남아야 한다.
TEST(PlacedNetActors_TellsKeptFromDestroyed) {
    enum class Before : uint8 {
        Nothing,
        TurnOff,
        StopKeeping,
        StopRemoving,
        // 끊은 뒤 다시 만들고 켠다.
        Regenerate
    };
    RosterScene scene;
    REQUIRE(scene.ready);
    for (const Before before : {Before::Nothing, Before::TurnOff, Before::StopKeeping,
                                Before::StopRemoving, Before::Regenerate}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        ObjectHandle actor = scene.Find(*world, MemberPlain);
        const PlacedNetActor* place = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
        REQUIRE(place != nullptr);
        if (before == Before::TurnOff) {
            REQUIRE(SetReplicated(*world, actor, false));
        } else if (before != Before::Nothing) {
            REQUIRE(StopReplication(*world, actor, before != Before::StopRemoving));
        }

        if (before == Before::Regenerate) {
            actor = Regenerate(scene, *world, actor);
            REQUIRE(!actor.IsNull());
            CHECK(place->actor == actor);
            REQUIRE(SetReplicated(*world, actor, true));
        }

        // 살아 있는 것에는 서지 않는다.
        CHECK(!place->keptOnClients);
        REQUIRE(world->DestroyActor(actor));
        REQUIRE(world->Settle());
        CHECK(place->actor.IsNull());
        CHECK(place->keptOnClients == (before == Before::TurnOff || before == Before::StopKeeping));
        REQUIRE(world->Shutdown());
    }

    // 저장에서 없어진 것도 같다.
    for (const bool replicated : {true, false}) {
        UniquePtr<World> world = scene.MakeWorld(true);
        REQUIRE(world);
        world->SetKeepsPlacedNetActors(true);
        RosterSave save;
        save.entries[0].entity = scene.entities[MemberPlain];
        save.entries[0].arrival.removed = true;
        save.entries[0].arrival.replicated = replicated;
        save.entryCount = 1;
        REQUIRE(world->SetSaveSource(&save));
        const ObjectHandle level = scene.Open(*world);
        REQUIRE(!level.IsNull());
        REQUIRE(world->Settle());
        const PlacedNetActor* place = world->FindPlacedNetActor(level, scene.entities[MemberPlain]);
        REQUIRE(place != nullptr);
        CHECK(place->actor.IsNull() && !place->restored);
        CHECK(place->keptOnClients == !replicated);
        CHECK(world->RemovedNetActors(level).IsEmpty());
        REQUIRE(world->SetSaveSource(nullptr));
        REQUIRE(world->Shutdown());
    }
}

// 파괴를 기다리는 Actor는 다시 받을 수 없다.
TEST(PlacedNetActors_ReclaimRejectsADyingActor) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(false);
    REQUIRE(world);
    REQUIRE(!scene.Open(*world).IsNull());
    const ObjectHandle plain = scene.Find(*world, MemberPlain);
    REQUIRE(world->ReleaseReceivedActor(plain));
    REQUIRE(world->DestroyActor(plain));
    CHECK(world->ReclaimReceivedActor(plain).Error() == ErrorCode::Destroyed);
    CHECK(!world->IsActorHeldByServer(plain));
    REQUIRE(world->Settle());
    REQUIRE(world->Shutdown());
}

// 배치 묶음의 어느 할당이 실패해도 앞 묶음의 명단은 그대로다.
TEST(PlacedNetActors_FailedPlacementLeavesTheBody) {
    constexpr uint64 MaxAttempts = 500;
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(true);
    REQUIRE(world);
    world->SetKeepsPlacedNetActors(true);
    auto level = scene.Adopt(*world);
    REQUIRE(level);
    RosterExpander expander{scene.allocator};
    usize failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        const bool adopted = expander.Adopt(*world, level.Value(), 0);
        finished = scene.failing.Attempts() < attempt;
        scene.failing.DisableFailure();
        if (!adopted) {
            ++failures;
            CHECK(world->PlacedNetActors(level.Value()).Size() == 2);
            CHECK(world->PlacedNetParts(level.Value()).Size() == 3);
            continue;
        }

        CHECK(world->PlacedNetActors(level.Value()).Size() == 3);
        CHECK(world->PlacedNetParts(level.Value()).Size() == 5);
        finished = true;
    }

    CHECK(finished && failures > 3);
    REQUIRE(world->NotifyLevelAdoptionFinished(level.Value()));
    for (const PlacedNetActor& placed : world->PlacedNetActors(level.Value())) {
        CHECK(world->FindPlacedNetActor(level.Value(), placed.entity) == &placed);
        CHECK(world->IsPlacedNetActor(placed.actor));
    }

    REQUIRE(world->Shutdown());
}

// 펼친 배치도 클라이언트에서는 첫 hook부터 서버의 것이고, 첫 hook은 레벨 Transform을 적용한 자리를
// 본다.
TEST(PlacedNetActors_ClientHoldsExpandedPlacements) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> world = scene.MakeWorld(false);
    REQUIRE(world);
    LevelAdoptOptions options = RosterScene::MapOptions(SomeInstance);
    options.levelTransform.translation = Vec3d(LevelOffset, 0.0, 0.0);
    RosterLog log;
    PlacedActor::SetHook(&RosterLog::OnMoment, &log);
    RosterExpander expander{scene.allocator};
    const ObjectHandle level = OpenExpanded(scene, *world, expander, Move(options));
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE(!level.IsNull());
    const Span<const PlacedNetActor> actors = world->PlacedNetActors(level);
    REQUIRE(actors.Size() == 2 + ExpandedCount);
    for (const PlacedNetActor& placed : actors) {
        CHECK(world->IsActorHeldByServer(placed.actor));
        const usize first = log.First(
            [&](const RosterEvent& event) noexcept { return event.actor == placed.actor; });
        REQUIRE(first < log.count);
        CHECK(log.events[first].received);
        CHECK(log.events[first].moved == placed.replicateTransform);
    }

    // 본문의 셋이 등록과 깨기를 먼저 알린다.
    REQUIRE(log.count == (3 + ExpandedCount) * 2);
    for (usize index = 0; index < 6; ++index) {
        CHECK(log.events[index].rootX == LevelOffset);
    }

    REQUIRE(world->Shutdown());
}

} // namespace rocks::world_placed_net_actor_edge_tests_file
