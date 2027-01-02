#include "AnimationCompositionInstance.h"

#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// 재생 하나의 시작, 조작, 블렌드다. 진행과 이벤트는 AnimationCompositionInstanceAdvance.cpp에 있다.
namespace rocks::animation_composition_detail {

constexpr LogCategory LogAnimationCompositionInstance{"AnimationRuntime.CompositionInstance"};

AnimationCompositionPlayBlend
AnimationCompositionAssetBlend(const SharedPtr<const AnimationCompositionData>& data,
                               const AnimationCompositionBlendData& source) noexcept {
    AnimationCompositionPlayBlend blend;
    blend.time = source.time;
    blend.easing = source.easing;
    blend.mode = source.mode;
    blend.customCurve = SharedPtr<const TangentCurve>(data, &source.customCurve);
    blend.boneProfile = source.boneProfile;
    return blend;
}

bool IsValidAnimationCompositionBlend(const AnimationCompositionPlayBlend& blend) noexcept {
    const bool hasCurve = blend.customCurve && blend.customCurve->TryGetTimeRange().IsOk();
    return math::IsFinite(blend.time) && blend.time >= 0.0f &&
           (blend.easing != BlendEasing::Custom || hasCurve);
}

bool HasImmediateEvent(const Array<ClipEvent>& events) noexcept {
    for (const ClipEvent& event : events) {
        if (event.immediate) {
            return true;
        }
    }

    return false;
}

AnimationCompositionInstance::AnimationCompositionInstance(
    Allocator& allocator, AnimationCompositionHandle handle,
    const AnimationCompositionPlaySource& source, AnimationCompositionNoticeQueue& notices,
    AnimationCompositionInertialRequests& inertialRequests) noexcept
    : handle_(handle), source_(source), notices_(notices), inertialRequests_(inertialRequests),
      timeline_(allocator), stretch_(allocator), fires_(allocator), immediateStates_(allocator),
      ranges_(allocator), syncRanges_(allocator), motionRanges_(allocator), found_(allocator),
      hits_(allocator), queue_(allocator), tracker_(allocator), dispatch_(allocator),
      endDispatch_(allocator), script_(allocator) {
    hasImmediateEvents_ = HasImmediateEvent(Data().events);
    for (const SharedAnimationClip& clip : Data().clips) {
        hasImmediateEvents_ = hasImmediateEvents_ || HasImmediateEvent(clip.data->events);
    }
}

Result<void> AnimationCompositionInstance::Start(const AnimationCompositionPlaySettings& settings,
                                                 double now) noexcept {
    if (settings.resume && (settings.blendIn || settings.autoBlendOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto read = ReadStart(settings); !read) {
        return read;
    }

    if (auto read = ReadBlend(settings, now); !read) {
        return read;
    }

    ResetStartTime(now);
    UpdateBlendOutTime();
    firstPlace_.section = start_.section;
    firstPlace_.position = start_.position;
    SealPath();
    return Result<void>::Success();
}

Result<void>
AnimationCompositionInstance::ReadStart(const AnimationCompositionPlaySettings& settings) noexcept {
    if (!math::IsFinite(settings.playRate) ||
        !math::IsFinite(settings.playRate * Data().rateScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const AnimationCompositionLink> links =
        settings.resume ? settings.resume->linkOverrides : Span<const AnimationCompositionLink>{};
    if (auto built = BuildAnimationCompositionTimeline(Data().sections.View(), Data().length, links,
                                                       timeline_);
        !built) {
        return built;
    }

    uint32 section = 0;
    if (!settings.startSection.IsNone()) {
        section = timeline_.FindSection(settings.startSection);
        if (section == AnimationCompositionNoSection) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    } else if (settings.startPosition) {
        section = timeline_.SectionAt(*settings.startPosition);
        if (section == AnimationCompositionNoSection) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const AnimationCompositionTimelineSection& target = timeline_.Section(section);
    const float position = settings.startPosition ? *settings.startPosition : target.start;
    // 비교 방향 덕분에 NaN도 걸린다.
    if (!(position >= target.start && position <= target.end)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    paused_ = settings.resume && settings.resume->paused;
    const Optional<bool>& autoBlendOut =
        settings.resume ? settings.resume->autoBlendOut : settings.autoBlendOut;
    autoBlendOut_ = autoBlendOut ? *autoBlendOut : Data().autoBlendOut;
    start_.section = section;
    start_.position = position;
    return SetSpeed(settings.playRate);
}

Result<void>
AnimationCompositionInstance::ReadBlend(const AnimationCompositionPlaySettings& settings,
                                        double now) noexcept {
    if (!settings.resume) {
        const AnimationCompositionPlayBlend blend =
            settings.blendIn ? *settings.blendIn
                             : AnimationCompositionAssetBlend(source_.data, Data().blendIn);
        if (!IsValidAnimationCompositionBlend(blend)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        SetSpan(blend, 0.0f, 1.0f, now);
        return Result<void>::Success();
    }

    const AnimationCompositionPlayResume& resume = *settings.resume;
    const bool blendsIn = resume.phase == AnimationCompositionBlendPhase::In;
    AnimationCompositionPlayBlend blend = resume.blend;
    // 시작한 순간의 자세 차이를 모르므로 받은 시간대로 섞는다(7.4절).
    blend.mode = CompositionBlendMode::Standard;
    if (blend.easing == BlendEasing::Custom && !blend.customCurve) {
        const AnimationCompositionPlayBlend asset = AnimationCompositionAssetBlend(
            source_.data, blendsIn ? Data().blendIn : Data().blendOut);
        if (asset.easing != BlendEasing::Custom) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        blend.customCurve = asset.customCurve;
    }

    const bool validWeight = resume.blendFrom >= 0.0f && resume.blendFrom <= 1.0f;
    const bool validElapsed = math::IsFinite(resume.blendElapsed) && resume.blendElapsed >= 0.0;
    if (!IsValidAnimationCompositionBlend(blend) || !validWeight || !validElapsed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    phase_ = resume.phase;
    SetSpan(blend, resume.blendFrom, blendsIn ? 1.0f : 0.0f, now - resume.blendElapsed);
    // 이미 지나간 BlendedIn은 다시 알리지 않는다.
    blendedInReported_ = resume.blendElapsed >= static_cast<double>(blend.time);
    return Result<void>::Success();
}

void AnimationCompositionInstance::RequestInertialBlendIn() noexcept {
    RequestInertialBlend(blend_, blend_.time);
}

void AnimationCompositionInstance::RequestInertialBlend(const AnimationCompositionPlayBlend& blend,
                                                        float duration) noexcept {
    if (blend.mode != CompositionBlendMode::Inertial) {
        return;
    }

    AnimationCompositionInertialRequest request;
    request.slotGroup = Data().slotGroup;
    request.duration = duration;
    request.boneProfile = blend.boneProfile;
    inertialRequests_.Set(request);
}

float AnimationCompositionInstance::WeightAt(double time) const noexcept {
    return EvaluateAnimationCompositionWeight(span_, time);
}

void AnimationCompositionInstance::WriteBlend(double now,
                                              AnimationSlotPlayback& out) const noexcept {
    out.weight = WeightAt(now);
    out.blendSteps.Clear();
    if (!UsesProfilesAt(now)) {
        return;
    }

    for (const PastStep& past : pastSteps_) {
        out.blendSteps.PushBack(past.step);
    }

    out.blendSteps.PushBack(StepAt(now));
}

Result<void> AnimationCompositionInstance::ShareBlendCurves(
    Array<SharedPtr<const TangentCurve>>& out) const noexcept {
    for (const PastStep& past : pastSteps_) {
        if (past.step.customCurve != nullptr) {
            if (auto added = out.TryPushBack(past.curve); !added) {
                return added;
            }
        }
    }

    return span_.customCurve != nullptr ? out.TryPushBack(blend_.customCurve)
                                        : Result<void>::Success();
}

AnimationCompositionPosition AnimationCompositionInstance::Position() const noexcept {
    if (IsFollowing()) {
        AnimationCompositionPosition position;
        position.section = start_.section;
        position.position = start_.position;
        position.reachedEnd = followReachedEnd_;
        return position;
    }

    if (IsHandlingStart()) {
        // 섹션이 끝나는 순간이면 Locate는 이미 다음 섹션이다.
        AnimationCompositionPosition position;
        position.section = start_.section;
        position.position = start_.position;
        return position;
    }

    return LocateAnimationComposition(timeline_, start_, elapsed_);
}

bool AnimationCompositionInstance::IsAtSectionEnd(
    const AnimationCompositionPosition& position) const noexcept {
    return position.position == timeline_.Section(position.section).end;
}

AnimationCompositionPlayStatus AnimationCompositionInstance::Status(double now) const noexcept {
    const AnimationCompositionPosition position = Position();
    AnimationCompositionPlayStatus status;
    status.asset = source_.asset;
    status.section = timeline_.Section(position.section).name;
    status.position = position.position;
    status.playRate = playRate_;
    status.leader = leader_;
    status.paused = paused_;
    status.reachedEnd = position.reachedEnd;
    status.autoBlendOut = autoBlendOut_;
    status.weight = WeightAt(now);
    status.phase = phase_;
    status.blendFrom = span_.from;
    status.blendTime = static_cast<float>(span_.blendTime);
    status.blendElapsed = now - span_.startTime;
    status.blendEasing = span_.easing;
    status.blendBoneProfile = blend_.boneProfile;
    return status;
}

Result<void> AnimationCompositionInstance::CopyLinkOverrides(
    Array<AnimationCompositionLink>& out) const noexcept {
    out.Clear();
    for (uint32 index = 0; index < timeline_.SectionCount(); ++index) {
        const AnimationCompositionTimelineSection& section = timeline_.Section(index);
        AnimationCompositionLink link;
        link.section = section.name;
        if (section.next != AnimationCompositionNoSection) {
            link.nextSection = timeline_.Section(section.next).name;
        }

        if (link.nextSection == Data().sections[index].nextSection) {
            continue;
        }

        if (auto added = out.TryPushBack(link); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionInstance::Interrupt(const AnimationCompositionPlayBlend& blend,
                                             double now) noexcept {
    const bool wasActive = phase_ == AnimationCompositionBlendPhase::In;
    const bool wasInterrupted = phase_ == AnimationCompositionBlendPhase::Stopped;
    if (wasActive) {
        ReportBlendedIn(now);
    }

    // 이미 내려가는 중이면 더 빨리 끝날 때만 새 블렌드로 바꾼다(6.4절).
    const bool endsSooner = now + static_cast<double>(blend.time) < BlendEndTime();
    phase_ = AnimationCompositionBlendPhase::Stopped;
    if (wasActive || endsSooner) {
        // 이미 내려가는 중이면 UE처럼 시간만 바꾼다.
        AnimationCompositionPlayBlend next = wasActive ? blend : blend_;
        next.time = blend.time;
        next.mode = wasActive ? blend.mode : CompositionBlendMode::Standard;
        RequestInertialBlend(next, next.time);
        SetSpan(next, WeightAt(now), 0.0f, now);
    }

    UpdateBlendOutTime();
    if (wasActive) {
        Notify(AnimationCompositionNoticeKind::BlendingOut);
    }

    if (!wasInterrupted) {
        DropMoment();
        QueueImmediateEnds();
    }
}

AnimationCompositionPlayBlend AnimationCompositionInstance::AssetBlendOut() const noexcept {
    return AnimationCompositionAssetBlend(source_.data, Data().blendOut);
}

Result<void> AnimationCompositionInstance::CheckCanMove() const noexcept {
    // 따르는 재생의 자리와 연결은 leader가 정한다(6.12.1절).
    return IsInterrupted() || IsFollowing() ? Result<void>::Failure(ErrorCode::Unsupported)
                                            : Result<void>::Success();
}

Result<void> AnimationCompositionInstance::JumpToSection(Name section, double now) noexcept {
    if (auto allowed = CheckCanMove(); !allowed) {
        return allowed;
    }

    const uint32 found = timeline_.FindSection(section);
    if (found == AnimationCompositionNoSection) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 일시정지 중에도 재생하던 방향을 따른다.
    const bool forward = playRate_ * Data().rateScale >= 0.0f;
    const AnimationCompositionTimelineSection& target = timeline_.Section(found);
    MoveStart(found, forward ? target.start : target.end, now);
    ++revivals_;
    Reactivate(now);
    Notify(AnimationCompositionNoticeKind::SectionChanged, section);
    return Result<void>::Success();
}

Result<void> AnimationCompositionInstance::SetNextSection(Name section, Name next,
                                                          double now) noexcept {
    if (auto allowed = CheckCanMove(); !allowed) {
        return allowed;
    }

    const bool found =
        timeline_.FindSection(section) != AnimationCompositionNoSection &&
        (next.IsNone() || timeline_.FindSection(next) != AnimationCompositionNoSection);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 지나온 길은 옛 연결로 계산해야 하므로 먼저 시작점을 옮긴다.
    Rebase();
    AnimationCompositionLink link;
    link.section = section;
    link.nextSection = next;
    if (auto linked = timeline_.SetLink(link); !linked) {
        return linked;
    }

    DropMoment();
    UpdateBlendOutTime();
    ++linkChanges_;
    ++revivals_;
    Reactivate(now);
    return Result<void>::Success();
}

Result<void> AnimationCompositionInstance::SetPosition(float seconds, bool fireEvents,
                                                       double now) noexcept {
    if (auto allowed = CheckCanMove(); !allowed) {
        return allowed;
    }

    const uint32 section = timeline_.SectionAt(seconds);
    if (section == AnimationCompositionNoSection) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float from = Position().position;
    if (fireEvents && from != seconds) {
        // 섹션 연결을 따라가지 않고 두 위치를 바로 잇는 범위다. 시간은 쓰지 않으므로 배율은 아무
        // 값이나 된다.
        AnimationCompositionRange range;
        range.section = section;
        range.begin = from;
        range.end = seconds;
        range.enteredPosition = from;
        range.leavesAt = AnimationCompositionNever;
        found_.Clear();
        if (auto extracted = ExtractAnimationCompositionEvents(
                Data(), AnimationCompositionStart{},
                Span<const AnimationCompositionRange>(&range, 1), found_);
            !extracted) {
            return extracted;
        }

        const usize previous = hits_.Size();
        if (auto accepted = AcceptHits(false); !accepted) {
            // 축소는 실패하지 않는다.
            (void)hits_.TryResize(previous);
            return accepted;
        }
    }

    MoveStart(section, seconds, now);
    return Result<void>::Success();
}

Result<void> AnimationCompositionInstance::SetPlayRate(float rate) noexcept {
    if (IsFollowing()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!math::IsFinite(rate) || !math::IsFinite(rate * Data().rateScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Rebase();
    if (auto set = SetSpeed(rate); !set) {
        return set;
    }

    DropMoment();
    UpdateBlendOutTime();
    return Result<void>::Success();
}

Result<void> AnimationCompositionInstance::SetPaused(bool paused) noexcept {
    if (IsFollowing()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Rebase();
    paused_ = paused;
    start_.rate = Speed();
    DropMoment();
    UpdateBlendOutTime();
    return Result<void>::Success();
}

float AnimationCompositionInstance::Speed() const noexcept {
    return paused_ ? 0.0f : playRate_ * Data().rateScale;
}

Result<void> AnimationCompositionInstance::SetSpeed(float playRate) noexcept {
    // 일시정지는 배율을 바꾸지 않으므로 늘이기도 그대로다.
    if (auto updated = stretch_.Update(Data().stretchMarkers.View(), Data().length,
                                       playRate * Data().rateScale);
        !updated) {
        return updated;
    }

    playRate_ = playRate;
    start_.rate = Speed();
    start_.stretch = stretch_.IsUniform() ? nullptr : &stretch_;
    return Result<void>::Success();
}

void AnimationCompositionInstance::DropMoment() noexcept {
    if (hasMoment_) {
        hasMoment_ = false;
        fires_.Clear();
        nextFire_ = 0;
    }
}

void AnimationCompositionInstance::ResetStartTime(double time) noexcept {
    baseTime_ = time;
    elapsed_ = 0.0;
    leavesAt_ = AnimationCompositionNever;
    lastEnteredAt_ = AnimationCompositionNoRange;
}

void AnimationCompositionInstance::Rebase() noexcept {
    // 따르는 재생의 자리는 늘 시작점이다.
    if (IsHandlingStart() || IsFollowing()) {
        return;
    }

    const AnimationCompositionPosition position =
        LocateAnimationComposition(timeline_, start_, elapsed_);
    const bool samePoint =
        position.section == start_.section && position.position == start_.position;
    // 섹션이 끝나는 순간이면 이미 다음 섹션이지만 그 범위는 아직 모으지 않았다. 시작점이 섹션의
    // 끝이면 시간이 흐르지 않아도 그렇다.
    const bool entered =
        !position.reachedEnd && (elapsed_ >= leavesAt_ || (elapsed_ == 0.0 && !samePoint));
    entryPending_ = entryPending_ || entered;
    // 한 바퀴를 돌아 같은 자리에 왔으면 그 자리의 이벤트를 다시 부른다.
    const bool stayed = samePoint && !entered && lastEnteredAt_ <= 0.0;
    firedBeforeStart_ = firedBeforeStart_ && stayed;
    firedAfterStart_ = firedAfterStart_ && stayed;
    start_.section = position.section;
    start_.position = position.position;
    ResetStartTime(baseTime_ + elapsed_);
}

void AnimationCompositionInstance::Freeze() noexcept {
    DropMoment();
    frozen_ = true;
}

void AnimationCompositionInstance::MoveStart(uint32 section, float position, double now) noexcept {
    Rebase();
    ReportEntry();
    AddPathEntry();
    start_.section = section;
    start_.position = position;
    AddPathMove();
    ResetStartTime(now);
    firedBeforeStart_ = false;
    firedAfterStart_ = false;
    positionChanged_ = true;
    DropMoment();
    // 같은 자리에 남은 즉시 이벤트는 부르지 않는다(8.2절).
    fires_.Clear();
    nextFire_ = 0;
    ++frameMoves_;
    UpdateBlendOutTime();
}

void AnimationCompositionInstance::UpdateBlendOutTime() noexcept {
    blendOutAt_ = AnimationCompositionNever;
    blendOutTime_ = 0.0;
    if (ended_ || phase_ != AnimationCompositionBlendPhase::In || !autoBlendOut_) {
        return;
    }

    if (const auto end = FindAnimationCompositionEnd(timeline_, start_)) {
        const AnimationCompositionBlendOutTime out = FindAnimationCompositionBlendOut(
            *end, Data().blendOut.time, Data().blendOutTriggerTime);
        blendOutAt_ = baseTime_ + out.startTime;
        blendOutTime_ = out.duration;
    }
}

void AnimationCompositionInstance::Reactivate(double now) noexcept {
    if (phase_ != AnimationCompositionBlendPhase::AutoOut) {
        return;
    }

    Log::Warning(LogAnimationCompositionInstance,
                 "Animation composition {Asset} changed its section while blending out; it blends "
                 "in again and the motion may look wrong",
                 source_.asset);
    phase_ = AnimationCompositionBlendPhase::In;
    blendedInReported_ = false;
    const AnimationCompositionPlayBlend blendIn =
        AnimationCompositionAssetBlend(source_.data, Data().blendIn);
    SetSpan(blendIn, WeightAt(now), 1.0f, now);
    RequestInertialBlend(blendIn, blendIn.time);
    UpdateBlendOutTime();
}

void AnimationCompositionInstance::SetSpan(const AnimationCompositionPlayBlend& blend, float from,
                                           float to, double startTime) noexcept {
    // 블렌드가 바뀌는 순간과 프레임의 앞뒤만 본다. Custom 곡선이 중간에 더 올라가는 것은 세지
    // 않는다.
    peakWeight_ = math::Max(peakWeight_, from);
    RememberStep(startTime);
    blend_ = blend;
    span_.startTime = startTime;
    span_.from = from;
    span_.to = to;
    span_.blendTime =
        blend.mode == CompositionBlendMode::Inertial ? 0.0 : static_cast<double>(blend.time);
    span_.easing = blend.easing;
    span_.customCurve = blend.easing == BlendEasing::Custom ? blend_.customCurve.Get() : nullptr;
}

AnimationCompositionBlendStep AnimationCompositionInstance::StepAt(double time) const noexcept {
    AnimationCompositionBlendStep step;
    step.boneProfile = blend_.boneProfile;
    step.from = span_.from;
    step.to = span_.to;
    step.alpha = AnimationCompositionBlendAlpha(span_, time);
    step.easing = span_.easing;
    step.customCurve = span_.customCurve;
    return step;
}

bool AnimationCompositionInstance::UsesProfilesAt(double time) const noexcept {
    // UE처럼 블렌드가 거의 끝나면 프로필을 쓰지 않는다(FAnimMontageInstance::UpdateWeight).
    constexpr double MinProfileSeconds = 0.0001;
    const bool hasProfile = !blend_.boneProfile.IsNone() || !pastSteps_.IsEmpty();
    return hasProfile && BlendEndTime() - time >= MinProfileSeconds;
}

void AnimationCompositionInstance::RememberStep(double time) noexcept {
    if (!UsesProfilesAt(time)) {
        pastSteps_.Clear();
        return;
    }

    if (pastSteps_.Size() == pastSteps_.MaxCapacity) {
        for (usize index = 1; index < pastSteps_.Size(); ++index) {
            pastSteps_[index - 1] = Move(pastSteps_[index]);
        }

        (void)pastSteps_.PopBack();
    }

    pastSteps_.PushBack(PastStep{StepAt(time), blend_.customCurve});
}

double AnimationCompositionInstance::BlendEndTime() const noexcept {
    return span_.startTime + span_.blendTime;
}

double AnimationCompositionInstance::FinishTime() const noexcept {
    return phase_ == AnimationCompositionBlendPhase::In ? AnimationCompositionNever
                                                        : BlendEndTime();
}

void AnimationCompositionInstance::ReportEntry() noexcept {
    if (entryPending_) {
        entryPending_ = false;
        Notify(AnimationCompositionNoticeKind::SectionChanged,
               timeline_.Section(start_.section).name);
    }
}

void AnimationCompositionInstance::ReportBlendedIn(double time) noexcept {
    if (blendedInReported_ || phase_ != AnimationCompositionBlendPhase::In ||
        time < BlendEndTime()) {
        return;
    }

    blendedInReported_ = true;
    Notify(AnimationCompositionNoticeKind::BlendedIn);
}

void AnimationCompositionInstance::BeginAutoBlendOut() noexcept {
    const double startTime = blendOutAt_;
    const float duration = static_cast<float>(blendOutTime_);
    // 끝까지 남은 시간은 에셋의 블렌드 시간보다 짧을 수 있다(5.3절).
    const double span = AutoBlendOutSpan();
    const AnimationCompositionPlayBlend blendOut = AssetBlendOut();
    ReportBlendedIn(startTime);
    phase_ = AnimationCompositionBlendPhase::AutoOut;
    SetSpan(blendOut, WeightAt(startTime), 0.0f, startTime);
    span_.blendTime = span;
    RequestInertialBlend(blendOut, duration);
    UpdateBlendOutTime();
    Notify(AnimationCompositionNoticeKind::BlendingOut);
}

double AnimationCompositionInstance::AutoBlendOutSpan() const noexcept {
    return Data().blendOut.mode == CompositionBlendMode::Inertial ? 0.0 : blendOutTime_;
}

void AnimationCompositionInstance::End(double time) noexcept {
    ROCKS_ASSERT(!ended_);
    ended_ = true;
    DropMoment();
    endWeight_ = WeightAt(time);
    QueueImmediateEnds();
    AnimationCompositionNotice notice;
    notice.kind = AnimationCompositionNoticeKind::Ended;
    notice.handle = handle_;
    notice.asset = source_.asset;
    notice.interrupted = IsInterrupted();
    notices_.PushEnded(notice);
}

void AnimationCompositionInstance::Notify(AnimationCompositionNoticeKind kind,
                                          Name section) noexcept {
    pathEntered_ = pathEntered_ || kind == AnimationCompositionNoticeKind::SectionChanged;
    AnimationCompositionNotice notice;
    notice.kind = kind;
    notice.handle = handle_;
    notice.asset = source_.asset;
    notice.section = section;
    notice.interrupted = IsInterrupted();
    // 조작 함수는 자리를 미리 잡는다. 프레임 도중에는 실패할 수 있다.
    if (auto pushed = notices_.Push(notice); !pushed) {
        noticeFailure_ = pushed.Error();
        Log::Error(LogAnimationCompositionInstance,
                   "Animation composition {Asset} lost a state notice: {Error}", source_.asset,
                   ErrorCodeName(pushed.Error()));
    }
}

} // namespace rocks::animation_composition_detail
