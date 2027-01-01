#include "NetWorldReplication.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"
#include "NetWorldScene.h"

#include <Core/Assert.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 딸린 Actor를 등록하는 부분이다(Docs/Design/GameNetworking 6.59절): 스스로 복제하지 않지만,
// 복제하는 Actor와 한 prefab으로 함께 생겨 클라이언트에도 있어야 하는 것이다. 만들기, 처음 상태,
// 붙은 곳, 없애기만 간다.
namespace rocks::net {
namespace net_world_companions_detail {

const PrefabActorOrigin* FindCandidate(const World& world, ObjectHandle actor) noexcept {
    const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor);
    return origin != nullptr && origin->companion && !world.IsPendingDestroy(actor) ? origin
                                                                                    : nullptr;
}

} // namespace net_world_companions_detail

void NetWorldReplication::QueueCompanion(ObjectHandle actor) noexcept {
    const PrefabActorOrigin* origin = net_world_companions_detail::FindCandidate(world_, actor);
    if (origin != nullptr && origin->instance->replicated && world_.IsActorAnnounced(actor)) {
        Enqueue(actor);
    }
}

void NetWorldReplication::Enqueue(ObjectHandle actor) noexcept {
    if (queued_.Contains(actor)) {
        return;
    }

    if (!queued_.Add(actor)) {
        sweep_ = true;
        return;
    }

    if (!waiting_.TryPushBack(actor)) {
        (void)queued_.Erase(actor);
        sweep_ = true;
    }
}

void NetWorldReplication::NotePrefabReplicated(ObjectHandle actor) noexcept {
    if (!world_.NotePrefabReplicated(actor)) {
        return;
    }

    // 아직 시작하지 않은 것은 시작할 때 SyncActor가 넣는다.
    for (const ObjectHandle other : world_.FindPrefabOrigin(actor)->instance->actors) {
        QueueCompanion(other);
    }
}

void NetWorldReplication::AdvanceCompanions() noexcept {
    usize kept = 0;
    bool full = false;
    for (usize index = 0; index < waiting_.Size(); ++index) {
        const ObjectHandle actor = waiting_[index];
        if (full || !TryAddCompanion(actor)) {
            // 하나가 번호나 메모리를 얻지 못했으면 나머지도 그렇다.
            full = full || companionsFull_;
            waiting_[kept++] = actor;
        } else {
            (void)queued_.Erase(actor);
        }
    }

    companionsFull_ = false;
    (void)waiting_.TryResize(kept); // 줄이기는 실패하지 않는다
}

void NetWorldReplication::NoteNumbersFull() noexcept {
    companionsFull_ = true;
    if (!toldCompanionsWait_) {
        toldCompanionsWait_ = true;
        Log::Warning(LogNetGame, "Actors that clients create with their prefab wait for free "
                                 "object numbers (net.repl.max_objects)");
    }
}

bool NetWorldReplication::TryAddCompanion(ObjectHandle actor) noexcept {
    if (const NetObjectId object = replication_.Find(actor); !object.IsNull()) {
        // 그사이 등록되었거나, 복제를 켜서 바꿔 등록할 것이다.
        if (!replication_.IsCompanion(object) || !world_.WantsActorReplication(actor)) {
            return true;
        }

        if (!replication_.HasFreeNumber()) {
            NoteNumbersFull();
            return false;
        }

        SyncCompanion(actor, object);
        return true;
    }

    const PrefabActorOrigin* origin = net_world_companions_detail::FindCandidate(world_, actor);
    if (origin == nullptr) {
        return true;
    }

    if (const StringView why = WhyPrefabRefused(actor); !why.IsEmpty()) {
        RefuseCompanion(actor, why);
        return true;
    }

    // 붙은 곳이 먼저다. 그것을 받는 연결을 모르고 보내면 받지 않을 연결에도 간다.
    for (ObjectHandle leader = LeaderOf(actor);
         !leader.IsNull() && replication_.Find(leader).IsNull();) {
        // 그것도 딸린 것이면 먼저 등록한다. 맨 위의 것이므로 제 위에 기다릴 딸린 것이 없다.
        if (CanReplicate(leader) || !world_.IsActorAnnounced(leader) || !TryAddCompanion(leader)) {
            return false;
        }

        // 거절되었으면 그 아래의 것이 맨 위다.
        const ObjectHandle next = LeaderOf(actor);
        if (next == leader && replication_.Find(leader).IsNull()) {
            return false;
        }

        leader = next;
    }

    const Guid prefab = origin->instance->prefab.value;
    auto registered = RegisterCompanion(actor);
    if (registered) {
        if (RememberFirst(toldCreated_, prefab)) {
            Log::Debug(LogNetGame,
                       "Clients also create the actors of prefab {Prefab} that do not replicate. "
                       "Turn off CreateOnClients for the ones only the server needs",
                       prefab);
        }

        return true;
    }

    const ErrorCode error = registered.Error();
    if (IsGoneError(error)) {
        return true;
    }

    // 번호가 남았는데도 넘친 것은 기다려도 풀리지 않는다.
    const bool full = error == ErrorCode::CapacityExceeded && !replication_.HasFreeNumber();
    if (full) {
        NoteNumbersFull();
        return false;
    }

    if (IsTransientError(error)) {
        companionsFull_ = true;
        return false;
    }

    RefuseCompanion(actor, ErrorCodeName(error));
    return true;
}

Result<void> NetWorldReplication::RegisterCompanion(ObjectHandle actor) noexcept {
    // 번호가 찬 동안 패스마다 다시 온다. 만들고 버리지 않게 먼저 본다.
    if (!replication_.HasFreeNumber()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto origin = OriginOf(actor);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (auto read = ReadNetPlacedParts(world_, types_, actor, {}, baseParts_); !read) {
        return read;
    }

    auto created = placements_.TryCreate(actor, true);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    const ObjectHandle transform = created.Value();
    baseParts_[0].object = transform;
    NetObjectDesc desc = DescOf(actor, settings.Value());
    desc.origin = origin.Value();
    desc.origin.companion = true;
    auto registered = replication_.Register(desc, Context());
    auto done = registered ? placements_.TryStart(actor, transform)
                           : Result<void>::Failure(registered.Error());
    if (done) {
        done = owners_.TryTrack(actor, registered.Value());
    }

    if (done) {
        interestSource_.ApplySettings(actor, registered.Value(), settings.Value(), true);
        auto followed = FollowAudience(actor, registered.Value());
        done = followed ? Result<void>::Success() : Result<void>::Failure(followed.Error());
    }

    if (!done) {
        owners_.Untrack(actor);
        if (registered) {
            replication_.Unregister(registered.Value());
        }

        placements_.Drop(actor, transform);
        return done;
    }

    dependencies_.NoteRegistered(actor);
    CheckEntityFields(actor);
    return done;
}

void NetWorldReplication::RefuseCompanion(ObjectHandle actor, StringView why) noexcept {
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    const PrefabTold told{.prefab = origin->instance->prefab.value, .why = why};
    world_.EndPrefabCompanion(actor);
    NoteCannotLead(actor);
    if (RememberFirst(toldCompanions_, told)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Warning(LogNetGame,
                     "Clients do not create {Type} of prefab {Prefab}, which does not replicate: "
                     "{Why}",
                     type ? NetTypeName(type.Value()) : StringView("an actor"), told.prefab, why);
    }
}

void NetWorldReplication::SyncCompanion(ObjectHandle actor, NetObjectId object) noexcept {
    if (world_.WantsActorReplication(actor)) {
        // 지금 번호는 모든 연결이 그 끝을 안 뒤에야 돌아온다. 남은 번호가 없는데 끝내면 등록할 수
        // 없어 있던 것까지 잃는다.
        if (!replication_.HasFreeNumber()) {
            Enqueue(actor);
            return;
        }

        // 부분의 목록이 다르므로 새 객체로 보낸다.
        Log::Debug(LogNetGame,
                   "Actor #{Slot} started to replicate. Clients create it again; turn it on from "
                   "the start if it changes often",
                   actor.slot);
        EndObject(actor);
        Register(actor);
        return;
    }

    // 바꿔 등록하기를 기다리는 동안 다시 껐다. 바꿔 등록한 뒤에 끈 것과 같게 끝낸다.
    if (const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
        origin == nullptr || !origin->companion) {
        Unregister(actor);
        return;
    }

    // 자기 설정은 붙은 곳이 없을 때 쓴다.
    if (auto settings =
            world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); })) {
        interestSource_.ApplySettings(actor, object, settings.Value(), false);
    }

    placements_.MarkChanged(actor);
    if (!owners_.Tracks(actor, object) && !owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }
}

bool NetWorldReplication::CanReplicate(ObjectHandle actor) const noexcept {
    if (!actor.IsNull() && actor == stopping_) {
        return true;
    }

    if (!world_.WantsActorReplication(actor) || IsInUnknownLevel(actor)) {
        return false;
    }

    const auto level = world_.GetActorLevel(actor);
    const PlacedLevel* entry =
        level && world_.IsActorPlacedInNetLevel(actor) ? FindLevel(level.Value()) : nullptr;
    return entry == nullptr || !entry->refused;
}

void NetWorldReplication::NoteCannotLead(ObjectHandle actor) noexcept {
    if (placements_.CompanionCount() != 0) {
        placements_.MarkAttachedTo(actor);
    }
}

bool NetWorldReplication::IsOrBecomesCompanion(ObjectHandle actor) const noexcept {
    if (const NetObjectId object = replication_.Find(actor); !object.IsNull()) {
        return replication_.IsCompanion(object);
    }

    const PrefabActorOrigin* origin = net_world_companions_detail::FindCandidate(world_, actor);
    return origin != nullptr && origin->instance->replicated;
}

bool NetWorldReplication::WillHaveNumber(ObjectHandle object) noexcept {
    if (!PendingRootOf(object).IsNull()) {
        return true;
    }

    const PrefabActorOrigin* origin = net_world_companions_detail::FindCandidate(world_, object);
    if (origin == nullptr || !replication_.Find(object).IsNull() ||
        !WhyPrefabRefused(object).IsEmpty()) {
        return false;
    }

    // 함께 만든 것 가운데 복제하는 것이 등록되면 딸린 것이 된다.
    bool will = origin->instance->replicated;
    for (const ObjectHandle other : origin->instance->actors) {
        will = will || MayRegister(other);
    }

    return will;
}

ObjectHandle NetWorldReplication::LeaderOf(ObjectHandle actor) const noexcept {
    ObjectHandle last = actor;
    ObjectHandle companion;
    ObjectHandle component = ParentOf(world_, RootOf(world_, actor));
    for (; !component.IsNull(); component = ParentOf(world_, component)) {
        const ObjectHandle owner = world_.GetOwningActor(component);
        if (owner != last && owner != actor && CanReplicate(owner)) {
            return owner;
        }

        // 루트가 아닌 것을 지나 만난 것은 거꾸로 이쪽에 붙어 있을 수 있다.
        if (component == RootOf(world_, owner) && IsOrBecomesCompanion(owner)) {
            companion = owner;
        }

        last = owner;
    }

    return companion;
}

Result<bool> NetWorldReplication::FollowAudience(ObjectHandle actor, NetObjectId object) noexcept {
    using Followed = Result<bool>;
    if (const ObjectHandle leader = LeaderOf(actor); !leader.IsNull()) {
        // 아직 등록하지 않았으면 앞의 것을 둔다. 등록하면 붙은 것이 표시된다.
        const NetObjectId from = replication_.Find(leader);
        if (from.IsNull()) {
            return Followed::Success(false);
        }

        auto copied = replication_.CopyAudience(object, from);
        if (!copied) {
            return copied;
        }

        const bool regrouped = NoteFollowed(interestSource_.FollowLeader(object, from));
        return Followed::Success(regrouped || copied.Value());
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    if (!settings) {
        return IsGoneError(settings.Error()) ? Followed::Success(false)
                                             : Followed::Failure(settings.Error());
    }

    auto set = replication_.SetAudience(
        object, AudienceOf(actor, settings.Value(), owners_.FindConnection(actor)));
    if (!set) {
        return set;
    }

    const bool regrouped = NoteFollowed(interestSource_.FollowRoot(actor, object));
    return Followed::Success(regrouped || set.Value());
}

bool NetWorldReplication::NoteFollowed(const NetInterestSource::Followed& followed) noexcept {
    if (!followed.newRoot.IsNull()) {
        placements_.MarkAttachedTo(followed.newRoot);
    }

    return followed.isChanged;
}

bool NetWorldReplication::FollowAudiences() noexcept {
    if (!TryFollowAudiences()) {
        return false;
    }

    CheckFollowed();
    followedMarks_ = replication_.AudienceMarks();
    return true;
}

bool NetWorldReplication::TryFollowAudiences() noexcept {
    RecheckAfterLoss();
    for (;;) {
        interestSource_.MarkUngrouped();
        // ServerReplication으로 바로 바꾼 것도 여기에 붙은 것이 안다.
        for (NetObjectId id = replication_.TakeAudienceChanged(); !id.IsNull();
             id = replication_.TakeAudienceChanged()) {
            placements_.MarkChanged(replication_.Parts(id)[0].object);
        }

        const auto moved = placements_.Take();
        if (!moved) {
            return false;
        }

        if (moved.Value().IsEmpty()) {
            return true;
        }

        bool complete = true;
        for (const MovedActor& entry : moved.Value()) {
            const NetObjectId object = replication_.Find(entry.actor);
            if (object.IsNull()) {
                continue;
            }

            // 붙은 곳이 그대로고 위쪽도 다시 정하라고 하지 않았다. 거의 모든 이동이다.
            if (!entry.isRelinked && placements_.ReadsAtOnce()) {
                ++followsSkipped_;
                continue;
            }

            const bool isCompanion = replication_.IsCompanion(object);
            auto changed = isCompanion ? FollowAudience(entry.actor, object)
                                       : Result<bool>::Success(NoteFollowed(
                                             interestSource_.FollowRoot(entry.actor, object)));
            if (!changed) {
                world_.MarkActorMoved(entry.actor);
                complete = false;
            } else if (changed.Value()) {
                // 여기에 붙은 것은 스스로 움직이지 않았다.
                placements_.MarkAttachedTo(entry.actor);
            }
        }

        if (!complete) {
            return false; // 방금 표시한 것을 다시 꺼내면 끝나지 않는다
        }
    }
}

void NetWorldReplication::CheckFollowed() const noexcept {
#if ROCKS_BUILD_DEBUG
    for (const MovedActor& entry : placements_.Taken()) {
        const NetObjectId object = replication_.Find(entry.actor);
        if (object.IsNull()) {
            continue;
        }

        const ObjectHandle leader =
            replication_.IsCompanion(object) ? LeaderOf(entry.actor) : ObjectHandle{};
        if (leader.IsNull()) {
            ROCKS_ASSERT(interestSource_.IsFollowing(entry.actor, object));
            continue;
        }

        // 이끄는 것이 아직 등록되지 않았으면 앞의 것을 둔다.
        const NetObjectId from = replication_.Find(leader);
        ROCKS_ASSERT(from.IsNull() || (replication_.HasAudienceOf(object, from) &&
                                       interestSource_.IsFollowingLeader(object, from)));
    }
#endif
}

void NetWorldReplication::StopCompanionsOf(ObjectHandle actor) noexcept {
    // 끝내는 일은 component의 목록을 바꾸지 않는다. With 안에서 끝내지 않으려고 하나씩 읽는다.
    for (usize index = 0;; ++index) {
        ObjectHandle component;
        const auto found = world_.With<Actor>(actor, [&](Actor& value) noexcept {
            const auto components = value.Components();
            component = index < components.Size() ? components[index] : ObjectHandle{};
            return index < components.Size();
        });
        if (!found || !found.Value()) {
            return;
        }

        // 같은 Actor의 component 아래에 있는 것은 그 위의 것이 찾는다.
        const ObjectHandle parent = ParentOf(world_, component);
        if (parent.IsNull() || world_.GetOwningActor(parent) != actor) {
            StopCompanionsUnder(component);
        }
    }
}

void NetWorldReplication::StopCompanionsUnder(ObjectHandle component) noexcept {
    const ObjectHandle above = world_.GetOwningActor(component);
    for (usize index = 0;; ++index) {
        ObjectHandle child;
        const auto found =
            world_.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
                const auto children = scene.Children();
                child = index < children.Size() ? children[index] : ObjectHandle{};
                return index < children.Size();
            });
        if (!found || !found.Value()) {
            return;
        }

        const ObjectHandle owner = world_.GetOwningActor(child);
        if (owner != above && CanReplicate(owner)) {
            continue; // 그 아래의 것은 그 Actor를 따른다
        }

        StopCompanionsUnder(child);
        // 루트가 아닌 component만 붙은 것은 따로 서 있다.
        if (child == RootOf(world_, owner) &&
            net_world_companions_detail::FindCandidate(world_, owner) != nullptr) {
            StopObject(owner);
            // 등록하지 않은 후보도 뺀다. 두면 붙을 곳을 잃은 채 생긴다.
            world_.EndPrefabCompanion(owner);
        }
    }
}

StringView NetWorldReplication::WhyNoCompanion(ObjectHandle actor) const noexcept {
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    if (origin == nullptr) {
        return {};
    }

    if (!origin->companion) {
        const auto created = world_.With<Actor>(
            actor, [](Actor& value) noexcept { return value.Replication().createOnClients; });
        return created && !created.Value()
                   ? "clients do not create it with its prefab, because CreateOnClients is off"
                   : "clients do not create it with its prefab, because it replicated before or "
                     "was left out (see the log)";
    }

    if (!origin->instance->replicated) {
        return "clients create it once another actor of its prefab instance replicates";
    }

    if (!world_.IsActorAnnounced(actor)) {
        return "clients create it with its prefab, but it has not started yet";
    }

    const ObjectHandle leader = LeaderOf(actor);
    return !leader.IsNull() && replication_.Find(leader).IsNull()
               ? "clients create it with its prefab once the actor it is attached to is registered"
               : "clients create it with its prefab after the next send pass";
}

} // namespace rocks::net
