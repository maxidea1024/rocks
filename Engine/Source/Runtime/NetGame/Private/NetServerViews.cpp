#include "NetServerViews.h"

#include "NetGameLog.h"
#include "NetWorldScene.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::net {

NetServerViews::NetServerViews(World& world, NetServerReplication& replication,
                               uint64& lastView) noexcept
    : world_(world), replication_(replication), lastView_(lastView), connections_(NetAllocator()) {
}

NetServerViews::Connection* NetServerViews::Find(uint32 connection) noexcept {
    return connection != 0 && connection <= connections_.Size() &&
                   connections_[connection - 1].isUsed
               ? &connections_[connection - 1]
               : nullptr;
}

NetServerViews::Added* NetServerViews::Find(NetViewId view) noexcept {
    for (Connection& connection : connections_) {
        for (Added& added : connection.added) {
            if (!view.IsNull() && added.id == view) {
                return &added;
            }
        }
    }

    return nullptr;
}

Result<void> NetServerViews::TryAddConnection(uint32 connection) noexcept {
    if (connections_.Size() < connection) {
        if (auto grown = connections_.TryResize(connection); !grown) {
            return grown;
        }
    }

    connections_[connection - 1].isUsed = true; // 나머지는 RemoveConnection이 비웠다
    return Result<void>::Success();
}

void NetServerViews::RemoveConnection(uint32 connection) noexcept {
    if (Connection* found = Find(connection)) {
        *found = Connection{};
    }
}

bool NetServerViews::IsAlive(ObjectHandle actor) const noexcept {
    return world_.HasActor(actor) && !world_.IsPendingDestroy(actor);
}

bool NetServerViews::ReadEyes(ObjectHandle actor, Vec3d& place) const noexcept {
    // Controller는 Pawn의 눈을 답한다. 루트가 없는 것은 원점을 답하므로 묻지 않는다.
    const auto pawn = world_.With<Controller>(
        actor, [](Controller& value) noexcept { return value.PawnHandle(); });
    if (RootOf(world_, pawn ? pawn.Value() : actor).IsNull()) {
        return false;
    }

    Vec3d eyes;
    const auto seen = world_.With<Actor>(actor, [&](Actor& value) noexcept {
        Rotator<double> facing;
        return value.ActorEyesViewPoint(eyes, facing);
    });
    if (!seen || !seen.Value() || !eyes.IsFinite()) {
        return false;
    }

    place = eyes;
    return true;
}

NetServerViews::Viewer NetServerViews::Read(ObjectHandle controller) const noexcept {
    Viewer viewer;
    ObjectHandle director;
    (void)world_.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        director = value.CameraDirectorHandle();
        viewer.pawn = value.PawnHandle();
        viewer.hasOrigin = value.HasStreamingOrigin();
        viewer.origin = value.StreamingOrigin();
        viewer.originCount = value.StreamingOriginCount();
    });
    (void)world_.With<CameraDirector>(director, [&](CameraDirector& camera) noexcept {
        viewer.target = camera.ViewTarget();
        viewer.outgoing = camera.OutgoingViewTarget();
    });
    // 자기 PlayerController를 보는 것은 볼 대상이 없다는 뜻이다.
    for (ObjectHandle* seen : {&viewer.target, &viewer.outgoing, &viewer.pawn}) {
        if (*seen == controller) {
            *seen = {};
        }
    }

    if (const auto base = world_.With<Pawn>(
            viewer.pawn, [](Pawn& pawn) noexcept { return pawn.MovementBaseComponent(); })) {
        viewer.base = world_.GetOwningActor(base.Value());
    }

    return viewer;
}

void NetServerViews::Sync(uint32 connection, ObjectHandle controller, uint32 shown) noexcept {
    Connection* found = Find(connection);
    if (found == nullptr) {
        return;
    }

    const Viewer viewer = Read(controller);
    const auto indexOf = [this](ObjectHandle actor) noexcept {
        return replication_.Find(actor).Index();
    };
    // 다른 Controller를 보면 보이는 것은 그 Pawn이다. Controller는 주인만 받으므로 필수로 삼으면
    // 언제나 막힌다.
    const auto subjectOf = [this](ObjectHandle actor) noexcept {
        const auto pawn = world_.With<Controller>(
            actor, [](Controller& value) noexcept { return value.PawnHandle(); });
        return pawn ? pawn.Value() : actor;
    };
    const ObjectHandle target = subjectOf(viewer.target);
    const ObjectHandle outgoing = subjectOf(viewer.outgoing);
    const ObjectHandle pinned[] = {viewer.pawn, target, outgoing, viewer.base};
    static_assert(sizeof(pinned) / sizeof(pinned[0]) == sizeof(PinsFrom) / sizeof(PinsFrom[0]));
    for (usize pin = 0; pin < sizeof(pinned) / sizeof(pinned[0]); ++pin) {
        found->pins[pin] = indexOf(pinned[pin]);
    }

    replication_.Interest().SetPins(connection, Span<const uint32>(found->pins));
    const NetObjectId targets[] = {replication_.Find(target), replication_.Find(outgoing)};
    static_assert(sizeof(targets) / sizeof(targets[0]) <= NetMaxViewTargets);
    replication_.SetViewTargets(connection, Span<const NetObjectId>(targets));

    InlineArray<Vec3d, NetMaxInterestViews> views;
    static_assert(MaxOwnViews + NetMaxAddedViews <= NetMaxInterestViews);
    found->viewsFrom.Clear();
    const auto add = [&](const Vec3d& place, From from) noexcept {
        views.PushBack(place);
        found->viewsFrom.PushBack(from);
    };
    const auto look = [&](ObjectHandle actor, From from) noexcept {
        Vec3d eyes;
        const bool isSeen = !actor.IsNull() && ReadEyes(actor, eyes);
        if (isSeen) {
            add(eyes, from);
        }

        return isSeen;
    };
    const bool seesTarget = look(viewer.target, From::Target);
    const bool seesOutgoing = look(viewer.outgoing, From::Outgoing);
    if (!(seesTarget && viewer.pawn == viewer.target) &&
        !(seesOutgoing && viewer.pawn == viewer.outgoing) && !viewer.pawn.IsNull()) {
        const auto place = world_.With<Actor>(viewer.pawn, [](Actor& pawn) noexcept {
            return pawn.RootComponent().IsNull() ? Result<Vec3d>::Failure(ErrorCode::NotFound)
                                                 : Result<Vec3d>::Success(pawn.ActorLocation());
        });
        if (place && place.Value().IsFinite()) {
            add(place.Value(), From::Pawn);
        }
    }

    if (!views.IsEmpty()) {
        found->last.Clear();
        for (const Vec3d& view : views) {
            found->last.PushBack(view);
        }

        found->originCount = viewer.originCount;
    } else if (viewer.hasOrigin && viewer.originCount != found->originCount) {
        add(viewer.origin, From::Origin); // 마지막으로 본 뒤에 게임이 자리를 정했다
    } else {
        for (const Vec3d& view : found->last) {
            add(view, From::Last);
        }
    }

    for (usize index = found->added.Size(); index-- > 0;) {
        Added& added = found->added[index];
        if (!added.actor.IsNull()) {
            if (!IsAlive(added.actor)) {
                found->added.RemoveAtSwap(index);
                continue;
            }

            (void)ReadEyes(added.actor, added.place); // 읽지 못하면 마지막 자리다
        }

        add(added.place, From::Added);
    }

    replication_.Interest().SetViews(connection, views.View());
    if (views.IsEmpty() && !found->isTold && IsAlive(controller)) {
        found->isTold = true;
        Log::Warning(LogNetGame,
                     "Player {Player} looks at nothing and has no pawn, so it receives no actor "
                     "that replicates by distance unless it owns it. Call "
                     "PlayerController::SetStreamingOrigin or NetHost::AddView",
                     shown);
    }
}

StringView NetServerViews::NameOf(From from) noexcept {
    switch (from) {
    case From::Target:
        return "the view target of its camera";
    case From::Outgoing:
        return "the view target its camera is leaving";
    case From::Pawn:
        return "the pawn it plays";
    case From::Base:
        return "the actor its pawn stands on";
    case From::Origin:
        return "PlayerController::StreamingOrigin";
    case From::Last:
        return "where it looked last; it has no pawn or view target";
    case From::Added:
        return "NetHost::AddView";
    }

    return "the game";
}

void NetServerViews::Describe(uint32 connection, NetObjectId id,
                              StringBuilderBase& out) const noexcept {
    const NetObjectFilter filter = replication_.FilterOf(id);
    if (connection == 0 || connection > connections_.Size() ||
        (filter != NetObjectFilter::Spatial && filter != NetObjectFilter::Custom)) {
        return;
    }

    const Connection& viewer = connections_[connection - 1];
    const NetInterest& interest = replication_.Interest();
    const uint32 root = interest.RootOf(id.Index());
    for (usize pin = 0; pin < sizeof(PinsFrom) / sizeof(PinsFrom[0]); ++pin) {
        if (root != 0 && viewer.pins[pin] != 0 && interest.RootOf(viewer.pins[pin]) == root) {
            AppendObjectId(out.Append("  pin          "), replication_.IdAt(viewer.pins[pin]));
            out.Append(" is ").Append(NameOf(PinsFrom[pin])).Append("\n");
        }
    }

    const Span<const Vec3d> views = interest.ViewsOf(connection);
    for (usize view = 0; view < views.Size() && view < viewer.viewsFrom.Size(); ++view) {
        out.AppendFormat("  view {}       ({:.0f}, {:.0f}, {:.0f}) from ", view, views[view].x,
                         views[view].y, views[view].z)
            .Append(NameOf(viewer.viewsFrom[view]))
            .Append("\n");
    }
}

Result<Vec3d> NetServerViews::CheckActor(ObjectHandle actor) const noexcept {
    if (!IsAlive(actor)) {
        return Result<Vec3d>::Failure(ErrorCode::NotFound);
    }

    Vec3d place;
    return ReadEyes(actor, place) ? Result<Vec3d>::Success(place)
                                  : Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
}

Result<NetViewId> NetServerViews::Add(uint32 connection, ObjectHandle actor) noexcept {
    const auto place = CheckActor(actor);
    return place ? Add(connection, Added{.actor = actor, .place = place.Value()})
                 : Result<NetViewId>::Failure(place.Error());
}

Result<NetViewId> NetServerViews::Add(uint32 connection, const Vec3d& place) noexcept {
    return place.IsFinite() ? Add(connection, Added{.place = place})
                            : Result<NetViewId>::Failure(ErrorCode::InvalidArgument);
}

Result<NetViewId> NetServerViews::Add(uint32 connection, const Added& view) noexcept {
    Connection* found = Find(connection);
    if (found == nullptr) {
        return Result<NetViewId>::Failure(ErrorCode::NotFound);
    }

    if (found->added.Size() == NetMaxAddedViews) {
        return Result<NetViewId>::Failure(ErrorCode::CapacityExceeded);
    }

    Added added = view;
    added.id = NetViewId{++lastView_};
    found->added.PushBack(added);
    return Result<NetViewId>::Success(added.id);
}

Result<void> NetServerViews::Set(NetViewId view, ObjectHandle actor) noexcept {
    Added* found = Find(view);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto place = CheckActor(actor);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    found->actor = actor;
    found->place = place.Value();
    return Result<void>::Success();
}

Result<void> NetServerViews::Set(NetViewId view, const Vec3d& place) noexcept {
    Added* found = Find(view);
    if (found == nullptr || !place.IsFinite()) {
        return Result<void>::Failure(found == nullptr ? ErrorCode::NotFound
                                                      : ErrorCode::InvalidArgument);
    }

    found->actor = {};
    found->place = place;
    return Result<void>::Success();
}

void NetServerViews::Remove(NetViewId view) noexcept {
    for (Connection& connection : connections_) {
        for (usize index = 0; index < connection.added.Size() && !view.IsNull(); ++index) {
            if (connection.added[index].id == view) {
                connection.added.RemoveAtSwap(index);
                return;
            }
        }
    }
}

} // namespace rocks::net
