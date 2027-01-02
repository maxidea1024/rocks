#include "NetWorldReceiver.h"

#include "NetWorldScene.h"

#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 받은 자리를 보는 시각에 맞춰 놓는 부분이다(Docs/Design/GameNetworking 9.25절). 붙는 일은 모두
// Place가 한다. 여기서는 붙은 모양이 같은 동안의 자리만 옮긴다.
namespace rocks::net {

NetPlaceSample NetWorldReceiver::SampleOf(NetObjectId id,
                                          const ReceivedState& state) const noexcept {
    const NetPlacement& placement = state.placement;
    NetPlaceSample sample;
    sample.tick = NetTick::FromWire(replication_->PlacementTick(id));
    sample.transform.translation = placement.location;
    sample.transform.rotation = placement.rotation;
    sample.transform.scale = placement.scale;
    sample.velocity = state.velocity;
    sample.link = NetPlaceLink::Of(placement);
    sample.teleports = placement.teleports;
    return sample;
}

bool NetWorldReceiver::CanTrack(ObjectHandle actor, const Received& entry,
                                const NetPlacement& placement) const noexcept {
    // 이쪽이 옮기는 것은 마지막으로 놓은 자리에 있지 않다.
    if (!view_.IsValid() || IsSelfMoved(actor) || !entry.placed || !entry.exact ||
        entry.companion || entry.resumes || entry.usesFinalPlace || !placement.Follows() ||
        entry.follows != placement.follows || placement.mode == NetPlacementMode::None) {
        return false;
    }

    const ObjectHandle root = LastingRootOf(world_, actor);
    return !root.IsNull() && root == entry.root && ParentOf(world_, root) == entry.parent;
}

bool NetWorldReceiver::IsNews(ObjectHandle actor, const Received& entry,
                              const NetPlaceSample& sample) const noexcept {
    const auto* found = tracks_.Find(actor);
    const NetPlaceSample& newest = found != nullptr ? (*found)->Newest() : entry.sample;
    // 스텝이 없던 frame의 서버는 바뀐 값을 같은 tick으로 보낸다.
    return sample.tick > newest.tick ||
           (sample.tick == newest.tick && !sample.HasSameContent(newest));
}

bool NetWorldReceiver::OnlyTracks(ObjectHandle actor, const Received& entry,
                                  const NetPlaceSample& sample) const noexcept {
    ReceivedState state;
    if (!ReadPlacement(entry, state) || !CanTrack(actor, entry, state.placement)) {
        return false;
    }

    const auto* found = tracks_.Find(actor);
    const NetPlaceSample& base = found != nullptr ? (*found)->Base() : entry.sample;
    const bool relinks =
        !(sample.link == entry.sample.link) &&
        (view_.Since(sample.tick) >= 0.0 || sample.tick <= base.tick || base.link == sample.link);
    return IsNews(actor, entry, sample) && !relinks;
}

bool NetWorldReceiver::IsRelinkDue(const Received& entry, const NetPlacementTrack& track) noexcept {
    return track.Base().link == track.Newest().link && !(track.Base().link == entry.sample.link);
}

bool NetWorldReceiver::Track(ObjectHandle actor, const Received& entry,
                             const NetPlaceSample& sample) noexcept {
    if (!IsNews(actor, entry, sample)) {
        return false;
    }

    auto* found = tracks_.Find(actor);
    if (found == nullptr) {
        auto made = UniquePtr<NetPlacementTrack>::TryMake(NetAllocator(), NetAllocator(),
                                                          entry.sample, view_);
        if (!made || !tracks_.InsertOrAssign(actor, Move(made.Value()))) {
            return false; // 메모리가 없다. 바로 놓는다
        }

        found = tracks_.Find(actor);
    }

    NetPlacementTrack& track = **found;
    return track.Add(sample, trackSettings_) && !IsRelinkDue(entry, track);
}

void NetWorldReceiver::KeepTrack(ObjectHandle actor, const Received& entry, bool mayKeep) noexcept {
    auto* found = tracks_.Find(actor);
    if (found == nullptr) {
        return;
    }

    const NetPlaceSample& newest = (*found)->Newest();
    if (mayKeep && entry.exact && newest.tick == entry.sample.tick &&
        newest.HasSameContent(entry.sample)) {
        (*found)->Restart();
    } else {
        (void)tracks_.Erase(actor);
    }
}

void NetWorldReceiver::ResumeTrack(ObjectHandle actor, const Received& entry,
                                   const Transform& here) noexcept {
    if (!view_.IsValid() || !entry.exact || entry.sample.link.mode != NetPlacementMode::World) {
        return;
    }

    auto made =
        UniquePtr<NetPlacementTrack>::TryMake(NetAllocator(), NetAllocator(), entry.sample, view_);
    if (made) {
        made.Value()->ResumeFrom(here, trackSettings_);
        (void)tracks_.InsertOrAssign(actor, Move(made.Value())); // 없으면 놓은 자리에 그대로 있다
    }
}

bool NetWorldReceiver::FinishTrack(ObjectHandle actor) noexcept {
    if (!tracks_.Erase(actor)) {
        return true;
    }

    Received* entry = received_.Find(actor);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return true;
    }

    // 붙을 곳이 아직 없으면 지금 자리에 남는다.
    bool moved = false;
    if (MoveRoot(entry->id, actor, *entry, state.placement, state.velocity.Length(), moved) &&
        moved) {
        entry->sample = SampleOf(entry->id, state);
        entry->sample.speed = entry->speed;
        world_.SetReceivedVelocity(actor, state.velocity);
        return true;
    }

    return false;
}

void NetWorldReceiver::SetView(const NetViewTime& view, const NetTrackSettings& settings) noexcept {
    view_ = view;
    trackSettings_ = settings;
    replication_->SetViewTick(view.tick.ToWire());
    tracks_.ForEach([&](const ObjectHandle& actor, UniquePtr<NetPlacementTrack>& track) noexcept {
        const Received* entry = received_.Find(actor);
        if (entry == nullptr || entry->releasing) {
            return;
        }

        if (view.IsValid()) {
            track->Advance(view, settings);
        }

        if (!view.IsValid() || IsRelinkDue(*entry, *track)) {
            replication_->RequestPlace(entry->id);
        }
    });
    if (!view.IsValid()) {
        tracks_.Clear();
    }
}

void NetWorldReceiver::Interpolate(double elapsedSeconds) noexcept {
    settled_.Clear();
    // 옮기는 통지를 받은 코드는 tracks_를 바꾸지 못한다.
    tracks_.ForEach([&](const ObjectHandle& actor, UniquePtr<NetPlacementTrack>& track) noexcept {
        if (ShowTrack(actor, *track, elapsedSeconds)) {
            (void)settled_.TryPushBack(actor); // 넣지 못하면 다음 frame에 한다
        }
    });
    for (const ObjectHandle actor : settled_) {
        (void)tracks_.Erase(actor);
    }
}

bool NetWorldReceiver::ShowTrack(ObjectHandle actor, NetPlacementTrack& track,
                                 double elapsedSeconds) noexcept {
    Received* entry = received_.Find(actor);
    if (entry == nullptr || entry->releasing) {
        return true;
    }

    if (!(track.Base().link == entry->sample.link)) {
        return false; // 다시 붙일 때까지 지금 자리에 둔다
    }

    const ObjectHandle root = LastingRootOf(world_, actor);
    if (root.IsNull()) {
        return true; // 루트가 생기면 다시 놓는다(RequestRerooted)
    }

    if (root != entry->root || ParentOf(world_, root) != entry->parent) {
        replication_->RequestPlace(entry->id);
        return false;
    }

    const NetShownPlace shown = track.Show(elapsedSeconds, trackSettings_);
    if (!MoveShown(root, *entry, shown)) {
        replication_->RequestPlace(entry->id);
        return false;
    }

    world_.SetReceivedVelocity(actor, shown.velocity);
    if (!track.IsSettled()) {
        return false;
    }

    entry->sample = track.Base();
    return true;
}

} // namespace rocks::net
