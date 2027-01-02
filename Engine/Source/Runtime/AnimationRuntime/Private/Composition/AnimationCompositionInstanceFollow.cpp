#include "AnimationCompositionInstance.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 다른 재생이 지나간 구간을 그대로 지나가는 재생이다(Docs/Design/AnimationComposition 6.12절).
namespace rocks::animation_composition_detail {

constexpr LogCategory LogAnimationCompositionFollow{"AnimationRuntime.CompositionFollow"};

void AnimationCompositionInstance::SealPath() noexcept {
    // 들어간 섹션에서 아직 움직이지 않았어도 들어간 것은 전한다.
    AddPathEntry();
    path_.Seal(Position());
}

void AnimationCompositionInstance::AddPathEntry() noexcept {
    if (!pathEntered_) {
        return;
    }

    pathEntered_ = false;
    const AnimationCompositionPosition position = Position();
    AnimationCompositionPathPiece piece;
    piece.section = position.section;
    piece.begin = position.position;
    piece.end = position.position;
    piece.enters = true;
    path_.Add(piece);
}

void AnimationCompositionInstance::AddPathMove() noexcept {
    AnimationCompositionPathPiece piece;
    piece.section = start_.section;
    piece.begin = start_.position;
    piece.end = start_.position;
    path_.Add(piece);
}

void AnimationCompositionInstance::AddPathRange(const AnimationCompositionRange& range) noexcept {
    if (range.begin == range.end && !pathEntered_) {
        return;
    }

    AnimationCompositionPathPiece piece;
    piece.section = range.section;
    piece.begin = range.begin;
    piece.end = range.end;
    piece.enters = pathEntered_;
    piece.isPassed = true;
    pathEntered_ = false;
    path_.Add(piece);
}

Result<void> AnimationCompositionInstance::Follow(const AnimationCompositionInstance& leader,
                                                  double now) noexcept {
    if (!math::IsFinite(leader.playRate_ * Data().rateScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Rebase();
    if (auto set = SetSpeed(leader.playRate_); !set) {
        return set;
    }

    StartFollowing(leader.handle_);
    followSync_ = FollowSync::Synced;
    nextPathNumber_ = leader.path_.Total();
    skipsEntry_ = leader.pathEntered_;
    seenRevivals_ = leader.revivals_;
    followRate_ = leader.FollowedRate();
    CopyLinks(leader);
    UseFollowRate();

    const AnimationCompositionPosition position = leader.Position();
    const FollowedPlace place = PlaceOf(leader, position.section, position.position);
    followReachedEnd_ = position.reachedEnd;
    if (place.position == start_.position) {
        // 섹션이 만나는 자리면 섹션만 다를 수 있다.
        start_.section = place.section;
        UpdateBlendOutTime();
        return Result<void>::Success();
    }

    const bool changesSection = place.section != start_.section;
    MoveStart(place.section, place.position, now);
    if (changesSection) {
        Notify(AnimationCompositionNoticeKind::SectionChanged,
               timeline_.Section(place.section).name);
    }

    return Result<void>::Success();
}

void AnimationCompositionInstance::HoldForLeader(AnimationCompositionHandle leader) noexcept {
    Rebase();
    StartFollowing(leader);
    followSync_ = FollowSync::AwaitsLeader;
    followRate_ = 0.0f;
    UseFollowRate();
    UpdateBlendOutTime();
}

void AnimationCompositionInstance::StartFollowing(AnimationCompositionHandle leader) noexcept {
    ReportEntry();
    leader_ = leader;
    paused_ = false;
    followEnds_ = false;
    followReachedEnd_ = false;
    hasFollowTarget_ = false;
    skipsEntry_ = false;
    seenLinks_.Reset();
    script_.Clear();
    nextPiece_ = 0;
    DropMoment();
}

void AnimationCompositionInstance::StopFollowing(double now) noexcept {
    if (!IsFollowing()) {
        return;
    }

    leader_ = {};
    script_.Clear();
    nextPiece_ = 0;
    start_.rate = Speed();
    start_.stretch = stretch_.IsUniform() ? nullptr : &stretch_;
    ResetStartTime(now);
    UpdateBlendOutTime();
}

void AnimationCompositionInstance::ForgetLeaderPath() noexcept {
    // leader가 움직이지 않았으면 놓친 것이 없다.
    if (nextPiece_ < script_.Size()) {
        script_.Clear();
        nextPiece_ = 0;
        followSync_ = FollowSync::Skipped;
    }
}

float AnimationCompositionInstance::FollowedRate() const noexcept {
    return IsFollowing() ? followRate_ : Speed();
}

void AnimationCompositionInstance::UseFollowRate() noexcept {
    start_.rate = followRate_;
    // 늘이기는 자기 배율로 만든 것이다.
    const bool fits = followRate_ == Speed() && !stretch_.IsUniform();
    start_.stretch = fits ? &stretch_ : nullptr;
}

void AnimationCompositionInstance::CopyLinks(const AnimationCompositionInstance& leader) noexcept {
    if (seenLinks_ && *seenLinks_ == leader.linkChanges_) {
        return;
    }

    seenLinks_ = leader.linkChanges_;
    ++linkChanges_;
    for (uint32 index = 0; index < timeline_.SectionCount(); ++index) {
        const AnimationCompositionTimelineSection& section = timeline_.Section(index);
        const uint32 source = leader.timeline_.FindSection(section.name);
        if (source == AnimationCompositionNoSection) {
            continue;
        }

        const uint32 sourceNext = leader.timeline_.Section(source).next;
        uint32 next = AnimationCompositionNoSection;
        if (sourceNext != AnimationCompositionNoSection) {
            next = timeline_.FindSection(leader.timeline_.Section(sourceNext).name);
        }

        if (section.next == next) {
            continue;
        }

        AnimationCompositionLink link;
        link.section = section.name;
        link.nextSection =
            next == AnimationCompositionNoSection ? Name{} : timeline_.Section(next).name;
        const auto linked = timeline_.SetLink(link);
        ROCKS_ASSERT(linked.IsOk());
    }
}

AnimationCompositionInstance::FollowedPlace
AnimationCompositionInstance::PlaceOf(const AnimationCompositionInstance& leader, uint32 section,
                                      float position) const noexcept {
    FollowedPlace place;
    place.position = math::Clamp(position, 0.0f, timeline_.Length());
    place.section = timeline_.FindSection(leader.timeline_.Section(section).name);
    if (place.section != AnimationCompositionNoSection) {
        const AnimationCompositionTimelineSection& own = timeline_.Section(place.section);
        if (place.position >= own.start && place.position <= own.end) {
            return place;
        }
    }

    place.section = timeline_.SectionAt(place.position);
    ROCKS_ASSERT(place.section != AnimationCompositionNoSection);
    return place;
}

AnimationCompositionPathPiece
AnimationCompositionInstance::PieceOf(const AnimationCompositionInstance& leader,
                                      const AnimationCompositionPathPiece& piece) const noexcept {
    const FollowedPlace begin = PlaceOf(leader, piece.section, piece.begin);
    const FollowedPlace end = PlaceOf(leader, piece.section, piece.end);
    AnimationCompositionPathPiece own;
    own.section = end.section;
    own.end = end.position;
    own.enters = piece.enters;
    // 한 섹션에 들어맞지 않으면 끝으로 옮기기만 한다.
    const bool fits =
        begin.section == end.section && begin.position == piece.begin && end.position == piece.end;
    own.begin = fits ? begin.position : end.position;
    own.isPassed = piece.isPassed && fits;
    return own;
}

Result<void>
AnimationCompositionInstance::TakeLeaderPath(const AnimationCompositionInstance& leader,
                                             double now) noexcept {
    ROCKS_ASSERT(IsFollowing() && leader.handle_ == leader_);
    Result<void> result = Result<void>::Success();
    if (leader.playRate_ != playRate_ && math::IsFinite(leader.playRate_ * Data().rateScale)) {
        result = SetSpeed(leader.playRate_);
    }

    followRate_ = leader.FollowedRate();
    UseFollowRate();
    CopyLinks(leader);
    if (followSync_ == FollowSync::AwaitsLeader) {
        seenRevivals_ = leader.revivals_;
    } else if (seenRevivals_ != leader.revivals_) {
        seenRevivals_ = leader.revivals_;
        ++revivals_;
        Reactivate(now);
    }

    followEnds_ = leader.ended_;
    const AnimationCompositionPath& path = leader.path_;
    if (nextPathNumber_ > path.Sealed() && followSync_ == FollowSync::Synced) {
        // 확정하지 않은 자리까지 이미 가 있다.
        return result;
    }

    bool jumps = followSync_ == FollowSync::Skipped;
    if (followSync_ == FollowSync::AwaitsLeader) {
        // leader가 방금 시작했다. 시작한 자리부터 함께 간다.
        nextPathNumber_ = 0;
        jumps = path.Oldest() > 0;
        if (!jumps) {
            const FollowedPlace place =
                PlaceOf(leader, leader.firstPlace_.section, leader.firstPlace_.position);
            AddPiece({place.section, place.position, place.position, false}, result);
        }
    } else if (!jumps && nextPathNumber_ < path.Oldest()) {
        jumps = true;
        Log::Warning(LogAnimationCompositionFollow,
                     "Animation composition {Asset} fell more than {Limit} section ranges behind "
                     "the one it follows; it jumps ahead and the events and root motion between "
                     "are dropped",
                     source_.asset, AnimationCompositionPath::Capacity);
    }

    for (uint64 number = nextPathNumber_; !jumps && number < path.Sealed(); ++number) {
        AnimationCompositionPathPiece piece = PieceOf(leader, path.At(number));
        piece.enters = piece.enters && !skipsEntry_;
        skipsEntry_ = false;
        AddPiece(piece, result);
    }

    skipsEntry_ = false;

    followSync_ = FollowSync::Synced;
    nextPathNumber_ = path.Sealed();
    const AnimationCompositionPosition& position = path.SealedPosition();
    followTarget_ = PlaceOf(leader, position.section, position.position);
    followReachedEnd_ = position.reachedEnd;
    hasFollowTarget_ = true;
    if (jumps) {
        script_.Clear();
        nextPiece_ = 0;
    }

    return result;
}

void AnimationCompositionInstance::AddPiece(const AnimationCompositionPathPiece& piece,
                                            Result<void>& result) noexcept {
    // 담지 못한 구간은 건너뛴다. 다음 구간이나 마지막 자리로 옮겨진다.
    if (auto added = script_.TryPushBack(piece); !added && result) {
        result = Move(added);
    }
}

void AnimationCompositionInstance::PlaceOnPath(uint32 section, float position,
                                               bool enters) noexcept {
    const bool isSameSection = section == start_.section;
    const bool isSamePosition = position == start_.position;
    if (isSameSection && isSamePosition && !enters) {
        return;
    }

    firedBeforeStart_ = false;
    firedAfterStart_ = false;
    positionChanged_ = positionChanged_ || !isSamePosition;
    if (!isSamePosition) {
        // 앞서 들어간 섹션을 아직 전하지 않았으면 떠나기 전에 적는다.
        AddPathEntry();
    }

    start_.section = section;
    start_.position = position;
    // 섹션에 들어간 것은 뒤따르는 구간이 전한다. 옮긴 것으로 적으면 이 재생을 따르는 재생이 다르게
    // 지나간다.
    if (!isSamePosition && !enters) {
        AddPathMove();
    }

    // 섹션이 만나는 자리에서 섹션만 다르면 들어간 구간이 뒤에 온다.
    if (enters || (!isSameSection && !isSamePosition)) {
        Notify(AnimationCompositionNoticeKind::SectionChanged, timeline_.Section(section).name);
    }
}

void AnimationCompositionInstance::BeginPath(double time) noexcept {
    ROCKS_ASSERT(HasPathLeft());
    pathStarted_ = true;
    // 이 재생의 시간은 프레임의 끝에 있다. 구간은 시간을 쓰지 않는다.
    ResetStartTime(time);
}

Result<void> AnimationCompositionInstance::StepPath() noexcept {
    ROCKS_ASSERT(HasPathLeft() && pathStarted_);
    Result<void> result = Result<void>::Success();
    while (nextPiece_ < script_.Size()) {
        AnimationCompositionPathPiece& piece = script_[nextPiece_];
        const bool wasChanged = positionChanged_;
        PlaceOnPath(piece.section, piece.begin, piece.enters);
        piece.enters = false;
        if (piece.begin != piece.end) {
            if (WalkPiece(piece.end, result)) {
                // 나머지는 처리기가 돌아온 뒤에 지나간다.
                piece.begin = start_.position;
                return result;
            }
        } else if (piece.isPassed) {
            // leader는 흘러 들어갔으므로 옮긴 자리로 보지 않는다.
            positionChanged_ = wasChanged;
            if (auto passed = PassPlace(); !passed && result) {
                result = Move(passed);
            }
        }

        ++nextPiece_;
    }

    script_.Clear();
    nextPiece_ = 0;
    if (hasFollowTarget_) {
        hasFollowTarget_ = false;
        PlaceOnPath(followTarget_.section, followTarget_.position, false);
    }

    // 옮긴 자리에 걸친 즉시 구간 이벤트를 맞춰 본다.
    if (positionChanged_ && WalkPiece(start_.position, result)) {
        return result;
    }

    positionChanged_ = false;
    FinishPath();
    return result;
}

bool AnimationCompositionInstance::WalkPiece(float end, Result<void>& result) noexcept {
    const auto record = [&result](Result<void> step) noexcept {
        if (!step && result) {
            result = Move(step);
        }
    };

    AnimationCompositionRange range;
    range.section = start_.section;
    range.begin = start_.position;
    range.end = end;
    range.enteredPosition = start_.position;
    range.leavesAt = math::Abs(static_cast<double>(end) - static_cast<double>(start_.position));
    // 구간 안의 차례만 정하면 되므로 빠르기는 1이다.
    start_.rate = range.begin <= range.end ? 1.0f : -1.0f;
    start_.stretch = nullptr;
    if (hasImmediateEvents_ && !IsInterrupted()) {
        const auto found = FindMomentIn(range);
        if (!found) {
            fires_.Clear();
            record(Result<void>::Failure(found.Error()));
        } else if (found.Value()) {
            const Moment moment = moment_;
            range.end = moment.point.position;
            record(PassRange(range));
            ArriveOnPath(moment);
            return true;
        }
    }

    record(PassRange(range));
    if (range.begin != range.end) {
        firedBeforeStart_ = false;
        firedAfterStart_ = false;
        positionChanged_ = false;
        start_.position = range.end;
    }

    return false;
}

void AnimationCompositionInstance::ArriveOnPath(const Moment& moment) noexcept {
    const bool stayed = start_.position == moment.point.position;
    firedBeforeStart_ = firedBeforeStart_ && stayed;
    firedAfterStart_ = firedAfterStart_ && stayed;
    if (moment.point.order != PointOrder::Cut) {
        const bool leaves = moment.point.order == PointOrder::Leave;
        bool& fired = leaves == moment.forward ? firedAfterStart_ : firedBeforeStart_;
        fired = true;
    }

    start_.position = moment.point.position;
    positionChanged_ = !moment.reachesEvents;
}

Result<void>
AnimationCompositionInstance::PassRange(const AnimationCompositionRange& range) noexcept {
    return range.begin == range.end ? Result<void>::Success() : TakeRange(range);
}

Result<void> AnimationCompositionInstance::PassPlace() noexcept {
    AnimationCompositionRange range;
    range.section = start_.section;
    range.begin = start_.position;
    range.end = start_.position;
    range.enteredPosition = start_.position;
    start_.rate = 1.0f;
    start_.stretch = nullptr;
    return TakeRange(range);
}

Result<void>
AnimationCompositionInstance::TakeRange(const AnimationCompositionRange& range) noexcept {
    ++frameRanges_;
    Result<void> result = Result<void>::Success();
    if (!Data().syncMarkers.IsEmpty()) {
        result = syncRanges_.TryPushBack(range);
    }

    auto committed = Commit(range);
    return result ? Move(committed) : Move(result);
}

void AnimationCompositionInstance::FinishPath() noexcept {
    pathDone_ = true;
    const double time = baseTime_;
    UseFollowRate();
    UpdateBlendOutTime();
    if (blendOutAt_ <= time) {
        BeginAutoBlendOut();
    }

    if (const double finish = FinishTime(); finish <= time) {
        End(finish);
        return;
    }

    ReportBlendedIn(time);
    if (followEnds_) {
        StopFollowing(time);
    }
}

} // namespace rocks::animation_composition_detail
