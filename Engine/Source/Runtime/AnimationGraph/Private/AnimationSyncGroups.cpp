#include "AnimationSyncGroups.h"

#include "AnimationGraphUnit.h"

#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <AnimationRuntime/SyncMarkerPlace.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_sync_groups {

// 늘 이끄는 역할의 점수다(7.1절). 누적 가중은 1을 넘지 않는다.
constexpr float AlwaysLeadScore = 2.0f;
// 따르기만 하는 재생은 누적 가중에 이것을 더해 늘 뒤에 선다.
constexpr float FollowScore = -2.0f;
// 편집기가 막 옮긴 재생은 누구보다 앞에 서서 나머지를 데려간다(21.7.4절).
constexpr float MovedScore = AlwaysLeadScore + 1.0f;
// 가중이 이보다 크면 다 들어온 것이다.
constexpr float FullWeight = 1.0f - 1.0e-5f;
// 이보다 가까운 두 마커 좌표는 같은 지점이다.
constexpr double SamePhase = 1.0e-6;

bool JoinsWhenBlended(AnimationSyncRole role) noexcept {
    return role == AnimationSyncRole::LeadWhenBlended ||
           role == AnimationSyncRole::FollowWhenBlended;
}

float ScoreOf(AnimationSyncRole role, float weight) noexcept {
    switch (role) {
    case AnimationSyncRole::AlwaysLead:
    case AnimationSyncRole::ExclusiveLead:
        return AlwaysLeadScore;
    case AnimationSyncRole::AlwaysFollow:
    case AnimationSyncRole::FollowWhenBlended:
        return FollowScore + weight;
    default:
        return weight;
    }
}

// 마지막으로 성공한 갱신이나 그 뒤의 실패한 갱신에 있었는지다.
bool WasRecent(uint64 past, uint64 succeeded) noexcept {
    return past != 0 && past >= succeeded;
}

} // namespace animation_sync_groups

void AnimationSyncGroups::ReleaseOldClips(uint64 succeeded) noexcept {
    for (AnimationSyncGroup& group : groups_) {
        if (!animation_sync_groups::WasRecent(group.update, succeeded)) {
            group.clip = nullptr;
        }
    }
}

void AnimationSyncGroups::Reset() noexcept {
    for (AnimationSyncGroup& group : groups_) {
        group.update = 0;
    }
}

Optional<AnimationSyncPoint> AnimationSyncGroups::Find(Name name, uint64 succeeded) const noexcept {
    for (const AnimationSyncGroup& group : groups_) {
        if (group.name == name && animation_sync_groups::WasRecent(group.update, succeeded)) {
            AnimationSyncPoint point = group.point;
            point.passed = group.passed.View();
            return Optional<AnimationSyncPoint>(point);
        }
    }

    return Optional<AnimationSyncPoint>();
}

bool AnimationSyncGroups::FollowsComposition(Name name, uint64 succeeded) const noexcept {
    for (const AnimationSyncGroup& group : groups_) {
        if (group.name == name) {
            return group.update == succeeded && group.followsComposition;
        }
    }

    return false;
}

Result<void> AnimationSyncGroups::Advance(const AnimationSyncUpdate& update) noexcept {
    players_.Clear();
    members_.Clear();
    order_.Clear();
    if (auto reserved = Reserve(update.playbacks.Size()); !reserved) {
        ForgetPassed(update.update);
        return reserved;
    }

    // 위에서 자리를 잡아 아래의 더하기는 실패하지 않는다.
    for (const AnimationPlaybackRecord& playback : update.playbacks) {
        (void)players_.TryPushBack(AnimationSyncPlayer(playback, update.deltaSeconds));
        players_.Last().Begin();
    }

    auto advanced = JoinAndAdvance(update);
    if (!advanced) {
        ForgetPassed(update.update);
    }

    // 시작한 진행은 실패해도 끝낸다.
    for (AnimationSyncPlayer& player : players_) {
        if (!player.HasEnded()) {
            player.EndAlone();
        }
    }

    return advanced;
}

void AnimationSyncGroups::ForgetPassed(uint64 update) noexcept {
    for (AnimationSyncGroup& group : groups_) {
        if (group.update != update) {
            group.passed.Clear();
        }
    }
}

Result<void> AnimationSyncGroups::JoinAndAdvance(const AnimationSyncUpdate& update) noexcept {
    for (uint32 player = 0; player < players_.Size(); ++player) {
        if (auto joined = Join(update, player); !joined) {
            return joined;
        }
    }

    if (members_.IsEmpty()) {
        return Result<void>::Success();
    }

    sources_.Clear();
    if (update.compositions != nullptr) {
        if (auto collected = update.compositions->CollectSyncSources(sources_); !collected) {
            return collected;
        }
    }

    // SortMembers가 실패하지 않게 한다.
    if (auto reserved = order_.TryReserve(members_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 group = 0; group < groups_.Size(); ++group) {
        if (auto advanced = AdvanceGroup(update, group); !advanced) {
            return advanced;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationSyncGroups::Join(const AnimationSyncUpdate& update, uint32 player) noexcept {
    using namespace animation_sync_groups;
    const AnimationSyncPlayer& playback = players_[player];
    const AnimationPlaybackRecord& source = update.playbacks[player];
    const AnimationPoseRecord& record = source.unit->Record(source.node);
    AnimationSyncRecord& sync = playback.Record();
    Name name;
    AnimationSyncRole role = sync.settings.role;
    if (sync.settings.method == AnimationSyncMethod::Group) {
        name = sync.settings.group;
    } else if (sync.settings.method == AnimationSyncMethod::Graph) {
        name = record.sync.group;
        role = record.sync.role;
    }

    const float weight = record.weight * playback.Share();
    // 이번 갱신에 처음 1이 된 것은 다음 갱신부터 들어간다.
    const bool wasFull = sync.wasFull;
    sync.wasFull = wasFull || weight >= FullWeight;
    if (name.IsNone() || !playback.CanMove() || (JoinsWhenBlended(role) && !wasFull)) {
        return Result<void>::Success();
    }

    if (playback.IsSample() && !CanSampleTakeSyncRole(role)) {
        role = AnimationSyncRole::CanLead;
    }

    auto group = FindOrAddGroup(name);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    Member member;
    member.player = player;
    member.group = group.Value();
    member.role = role;
    member.score = playback.IsMoved() ? MovedScore : ScoreOf(role, weight);
    member.continues = WasRecent(sync.update, update.succeeded) && sync.group == name;
    return members_.TryPushBack(member);
}

Result<uint32> AnimationSyncGroups::FindOrAddGroup(Name name) noexcept {
    for (uint32 group = 0; group < groups_.Size(); ++group) {
        if (groups_[group].name == name) {
            return Result<uint32>::Success(group);
        }
    }

    AnimationSyncGroup added(allocator_);
    added.name = name;
    if (auto pushed = groups_.TryPushBack(Move(added)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(groups_.Size() - 1));
}

void AnimationSyncGroups::SortMembers(uint32 group, bool follows) noexcept {
    using namespace animation_sync_groups;
    // members_는 갱신한 순서다. 점수가 같으면 먼저 갱신한 것이 앞이고, 늘 이끄는 것끼리는 나중에
    // 갱신한 것이 앞이다.
    const auto isBefore = [&](const Member& later, const Member& earlier) noexcept {
        return later.score > earlier.score ||
               (later.score == earlier.score && later.score == AlwaysLeadScore);
    };
    order_.Clear();
    for (uint32 index = 0; index < members_.Size(); ++index) {
        if (members_[index].group != group) {
            continue;
        }

        (void)order_.TryPushBack(index);
        for (usize at = order_.Size() - 1; at > 0 && isBefore(members_[index], At(at - 1)); --at) {
            order_[at] = order_[at - 1];
            order_[at - 1] = index;
        }
    }

    usize kept = follows ? 0 : math::Min<usize>(order_.Size(), 1);
    for (usize at = kept; at < order_.Size(); ++at) {
        const Member& member = At(at);
        if (member.role != AnimationSyncRole::ExclusiveLead &&
            !players_[member.player].IsSample()) {
            order_[kept] = order_[at];
            ++kept;
        }
    }

    while (order_.Size() > kept) {
        (void)order_.TryPopBack();
    }
}

const AnimationCompositionSyncSource* AnimationSyncGroups::FindSource(Name group) const noexcept {
    const AnimationCompositionSyncSource* found = nullptr;
    for (const AnimationCompositionSyncSource& source : sources_) {
        if (source.group == group && (found == nullptr || source.weight > found->weight)) {
            found = &source;
        }
    }

    return found;
}

bool AnimationSyncGroups::PutMarkersFirst() noexcept {
    usize at = 0;
    while (at < order_.Size() && players_[At(at).player].MarkerClip() == nullptr) {
        ++at;
    }

    if (at == order_.Size()) {
        return false;
    }

    for (; at > 0; --at) {
        const uint32 moved = order_[at];
        order_[at] = order_[at - 1];
        order_[at - 1] = moved;
    }

    return true;
}

Result<void> AnimationSyncGroups::PlanComposition(const AnimationSyncUpdate& update, uint32 group,
                                                  const AnimationCompositionSyncSource& source,
                                                  Optional<CompositionLead>& lead) noexcept {
    SortMembers(group, true);
    if (!PutMarkersFirst()) {
        return Result<void>::Success();
    }

    AnimationSyncMarkerTable::Track unused;
    bool usesMarkers = false;
    const Span<const ClipSyncMarker> markers = source.data->syncMarkers.View();
    if (auto built = BuildTracks(nullptr, markers, unused, usesMarkers); !built || !usesMarkers) {
        return built;
    }

    auto run = markers_.AddRun(markers, source.position);
    if (!run) {
        return Result<void>::Failure(run.Error());
    }

    // 앞뒤가 다른 동작이거나 첫 마커의 앞, 마지막 마커의 뒤다.
    if (!run.Value().matches) {
        return Result<void>::Success();
    }

    const SyncMarkerTimes times = markers_.Times(run.Value(), false);
    const auto coordinateOf = [&](float seconds) noexcept {
        return SyncMarkerCoordinate(
            times, math::Clamp(static_cast<double>(seconds), times.seconds[0], times.playLength));
    };
    CompositionLead planned;
    planned.endPhase = coordinateOf(source.position) + run.Value().phase;
    // 시간이 흐르지 않은 갱신은 지점만 맞춘다. 지나간 범위는 앞의 갱신이 이미 갔다.
    if (update.deltaSeconds > 0.0) {
        // 다른 섹션에서 지나온 만큼은 부분의 밖이라 0이 된다.
        for (const AnimationCompositionRange& range : source.ranges) {
            planned.distance += coordinateOf(range.end) - coordinateOf(range.begin);
        }
    }

    lead = planned;
    return Result<void>::Success();
}

Result<void> AnimationSyncGroups::AdvanceGroup(const AnimationSyncUpdate& update,
                                               uint32 group) noexcept {
    using namespace animation_sync_groups;
    AnimationSyncGroup& memory = groups_[group];
    Optional<CompositionLead> composition;
    // 컴포지션이 없었으면 이끌었을 재생이다.
    const Member* usual = nullptr;
    if (const AnimationCompositionSyncSource* const source = FindSource(memory.name)) {
        SortMembers(group, false);
        usual = order_.IsEmpty() ? nullptr : &At(0);
        if (auto planned = PlanComposition(update, group, *source, composition); !planned) {
            return planned;
        }
    }

    if (!composition) {
        SortMembers(group, false);
    }

    if (order_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Member& leader = At(0);
    AnimationSyncPlayer& lead = players_[leader.player];
    const bool usesMemory = !composition && !leader.continues && !lead.IsSample() &&
                            !lead.IsMoved() && !lead.Record().settings.startAtOwnPosition &&
                            WasRecent(memory.update, update.succeeded);
    AnimationSyncMarkerTable::Track memoryTrack;
    bool usesMarkers = composition.HasValue();
    if (!composition) {
        const AnimationClipData* const remembered = usesMemory ? memory.clip.Get() : nullptr;
        if (auto built = BuildTracks(remembered, {}, memoryTrack, usesMarkers); !built) {
            return built;
        }
    }

    if (usesMarkers) {
        // 아래의 Locate가 실패하지 않게 한다.
        if (auto reserved = memory.passed.TryReserve(markers_.CommonCount()); !reserved) {
            return reserved;
        }

        if (auto warned = WarnMismatch(update, memory); !warned) {
            return warned;
        }
    }

    if (composition) {
        // 컴포지션과 같은 지점으로 옮겨 같은 거리를 간다. 나머지는 이 재생을 따른다.
        FollowMarkers(leader, composition->endPhase, composition->distance);
    } else {
        Lead(memory, usesMemory, memoryTrack, usesMarkers);
    }

    const AnimationBlendPositionMove move = lead.Move();
    double endPhase = composition ? composition->endPhase : 0.0;
    double distance = composition ? composition->distance : 0.0;
    if (usesMarkers && !composition) {
        const SyncMarkerTimes times = markers_.Times(leader.track, lead.Loops());
        const ClipTravel travel = lead.Travel();
        const double end = SyncMarkerCoordinate(times, travel.endSeconds);
        endPhase = end + leader.track.phase;
        if (travel.Moved()) {
            distance = end - SyncMarkerCoordinate(times, travel.startSeconds) +
                       static_cast<double>(travel.loops) * static_cast<double>(leader.track.count);
        }
    }

    for (usize at = 1; at < order_.Size(); ++at) {
        const Member& member = At(at);
        if (usesMarkers && member.track.matches) {
            FollowMarkers(member, endPhase, distance);
        } else {
            FollowRatio(member, move);
        }
    }

    for (usize at = 0; at < order_.Size(); ++at) {
        AnimationSyncRecord& sync = players_[At(at).player].Record();
        sync.group = memory.name;
        sync.update = update.update;
        sync.usesMarkers = usesMarkers && At(at).track.matches;
        sync.leads = at == 0 && !composition;
    }

    if (!composition) {
        lead.Record().beyond = 0.0;
    } else if (usual != nullptr && usual->role == AnimationSyncRole::ExclusiveLead) {
        // 컴포지션이 사라지면 새로 들어온 것이 아니라 있던 자리에서 다시 이끈다.
        AnimationSyncRecord& sync = players_[usual->player].Record();
        sync.group = memory.name;
        sync.update = update.update;
        sync.usesMarkers = false;
        sync.leads = false;
    }

    memory.update = update.update;
    memory.followsComposition = composition.HasValue();
    // 이끄는 클립이 그대로인 동안에는 참조 수를 건드리지 않는다.
    const SharedPtr<const AnimationClipData>* const clip = lead.SharedMarkerClip();
    if (clip == nullptr) {
        memory.clip = nullptr;
    } else if (!(memory.clip == *clip)) {
        memory.clip = *clip;
    }

    memory.seconds = memory.clip ? lead.Travel().endSeconds : 0.0;
    memory.loop = lead.Loops();
    memory.ratio = move.to;
    if (usesMarkers) {
        markers_.Locate(*memory.clip, lead.Travel(), memory.loop, memory);
    } else {
        memory.point = AnimationSyncPoint();
        memory.passed.Clear();
    }

    return Result<void>::Success();
}

Result<void> AnimationSyncGroups::BuildTracks(const AnimationClipData* remembered,
                                              Span<const ClipSyncMarker> composition,
                                              AnimationSyncMarkerTable::Track& memory,
                                              bool& usesMarkers) noexcept {
    const AnimationClipData* const leader = players_[At(0).player].MarkerClip();
    if (leader == nullptr) {
        return Result<void>::Success();
    }

    if (auto begun = markers_.Begin(*leader); !begun) {
        return begun;
    }

    for (usize at = 1; at < order_.Size(); ++at) {
        if (const AnimationClipData* const clip = players_[At(at).player].MarkerClip()) {
            markers_.KeepCommon(clip->syncMarkers.View());
        }
    }

    if (!composition.IsEmpty()) {
        markers_.KeepCommon(composition);
    }

    if (!markers_.HasCommon()) {
        return Result<void>::Success();
    }

    for (usize at = 0; at < order_.Size(); ++at) {
        const AnimationClipData* const clip = players_[At(at).player].MarkerClip();
        if (clip == nullptr) {
            continue;
        }

        auto track = markers_.Add(*clip);
        if (!track) {
            return Result<void>::Failure(track.Error());
        }

        At(at).track = track.Value();
    }

    if (remembered != nullptr) {
        auto track = markers_.Add(*remembered);
        if (!track) {
            return Result<void>::Failure(track.Error());
        }

        memory = track.Value();
    }

    usesMarkers = true;
    return Result<void>::Success();
}

Result<void> AnimationSyncGroups::WarnMismatch(const AnimationSyncUpdate& update,
                                               AnimationSyncGroup& group) noexcept {
    for (usize at = 1; at < order_.Size() && !group.warned; ++at) {
        const AnimationSyncPlayer& follower = players_[At(at).player];
        if (follower.MarkerClip() == nullptr || At(at).track.matches) {
            continue;
        }

        AnimationSyncWarning warning;
        warning.group = group.name;
        warning.leader = players_[At(0).player].MarkerClipIndex();
        warning.follower = follower.MarkerClipIndex();
        if (auto pushed = update.warnings->TryPushBack(warning); !pushed) {
            return pushed;
        }

        group.warned = true;
    }

    return Result<void>::Success();
}

void AnimationSyncGroups::Lead(const AnimationSyncGroup& group, bool usesMemory,
                               const AnimationSyncMarkerTable::Track& memory,
                               bool usesMarkers) noexcept {
    const Member& leader = At(0);
    AnimationSyncPlayer& player = players_[leader.player];
    if (!usesMarkers) {
        player.EndFromRatio(usesMemory ? group.ratio : player.Ratio());
        return;
    }

    if (!usesMemory) {
        player.EndFrom(player.Seconds());
        return;
    }

    const Optional<double> phase = FindMemoryPhase(group, memory);
    player.EndFrom(phase ? FindNearestSyncMarker(markers_.Times(leader.track, player.Loops()),
                                                 markers_.Period(), *phase - leader.track.phase,
                                                 player.Seconds())
                               .seconds
                         : player.SecondsAt(group.ratio));
}

Optional<double>
AnimationSyncGroups::FindMemoryPhase(const AnimationSyncGroup& group,
                                     const AnimationSyncMarkerTable::Track& memory) const noexcept {
    if (memory.matches) {
        return Optional<double>(
            SyncMarkerCoordinate(markers_.Times(memory, group.loop), group.seconds) + memory.phase);
    }

    // 이끈 재생에 공통 이름이 모자란다. 이미 있던 재생 가운데 점수가 가장 큰 것이 이어 준다.
    for (usize at = 1; at < order_.Size(); ++at) {
        const Member& member = At(at);
        if (member.continues && member.track.matches) {
            return Optional<double>(StartCoordinate(member) + member.track.phase);
        }
    }

    return Optional<double>();
}

double AnimationSyncGroups::StartCoordinate(const Member& member) const noexcept {
    const AnimationSyncPlayer& player = players_[member.player];
    const AnimationSyncRecord& sync = player.Record();
    const double coordinate =
        SyncMarkerCoordinate(markers_.Times(member.track, player.Loops()), player.Seconds());
    return !player.Loops() && member.continues && sync.usesMarkers ? coordinate + sync.beyond
                                                                   : coordinate;
}

void AnimationSyncGroups::FollowMarkers(const Member& member, double endPhase,
                                        double distance) noexcept {
    AnimationSyncPlayer& player = players_[member.player];
    const bool loop = player.Loops();
    const SyncMarkerTimes times = markers_.Times(member.track, loop);
    const double period = static_cast<double>(markers_.Period());
    // 이끄는 재생이 출발한 지점이다.
    const double phase = endPhase - distance - member.track.phase;
    double start = player.Seconds();
    double coordinate = StartCoordinate(member);
    const double apart = coordinate - phase;
    if (math::Abs(apart - math::Round(apart / period) * period) >
        animation_sync_groups::SamePhase) {
        const SyncMarkerPlace place = FindNearestSyncMarker(times, markers_.Period(), phase, start);
        start = place.seconds;
        coordinate = place.coordinate;
    }

    ClipTravel travel{start, start, 0};
    if (distance != 0.0) {
        // 이끄는 재생이 마커에 닿았으면 이 재생도 정확히 닿는다. 반올림으로 바로 앞에 놓이면,
        // 다음에 이 재생이 이끌 때 그 마커를 다시 센다.
        const double end = coordinate + distance;
        const bool isOnMarker = endPhase == math::Round(endPhase);
        const SyncMarkerPlace place = PlaceSyncMarker(times, isOnMarker ? math::Round(end) : end);
        coordinate = place.coordinate;
        travel.endSeconds = place.seconds;
        travel.loops = CountClipTravelLoops(place.laps);
    }

    player.EndWith(travel);
    // 끝에 마커가 있으면 끝의 시간에서 되살린 좌표가 그 마커의 번호다. 되살린 좌표와의 차이를
    // 적어야 다음 갱신이 같은 지점에서 출발한다.
    player.Record().beyond =
        loop ? 0.0 : coordinate - SyncMarkerCoordinate(times, player.Travel().endSeconds);
}

void AnimationSyncGroups::FollowRatio(const Member& member,
                                      const AnimationBlendPositionMove& move) noexcept {
    AnimationSyncPlayer& player = players_[member.player];
    AnimationSyncRecord& sync = player.Record();
    if (player.Loops()) {
        player.EndWithRatio(move);
        sync.beyond = 0.0;
        return;
    }

    // 끝을 넘은 바퀴를 기억해, 이끄는 재생이 다음 바퀴를 돌아도 끝에 머문다.
    const double own = player.Ratio() + (member.continues && !sync.usesMarkers ? sync.beyond : 0.0);
    const double laps = own > 1.0 ? math::Ceil(own) - 1.0 : (own < 0.0 ? math::Floor(own) : 0.0);
    const double from = move.from + laps;
    const double to = move.to + laps + static_cast<double>(move.loops);
    const double end = math::Clamp(to, 0.0, 1.0);
    player.EndWithRatio({math::Clamp(from, 0.0, 1.0), end, 0});
    sync.beyond = to - end;
}

} // namespace rocks
