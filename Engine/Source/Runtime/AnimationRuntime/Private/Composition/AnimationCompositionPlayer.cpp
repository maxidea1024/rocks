#include "AnimationCompositionInstance.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationSlotSnapshot.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace animation_composition_detail {

constexpr LogCategory LogAnimationCompositionPlayer{"AnimationRuntime.CompositionPlayer"};

// 조작 하나가 재생마다 낼 수 있는 통지의 수다. 끊으면 BlendedIn과 BlendingOut, 옮기면 아직 내지
// 않은 SectionChanged와 새 SectionChanged다.
constexpr usize NoticesPerChange = 2;

} // namespace animation_composition_detail

AnimationCompositionPlayer::AnimationCompositionPlayer(Allocator& allocator) noexcept
    : allocator_(allocator), instances_(allocator), notices_(allocator),
      inertialRequests_(allocator) {
}

AnimationCompositionPlayer::~AnimationCompositionPlayer() noexcept = default;

Result<AnimationCompositionHandle>
AnimationCompositionPlayer::Play(const AnimationCompositionPlaySource& source,
                                 const AnimationCompositionPlaySettings& settings,
                                 AnimationCompositionHandle handle) noexcept {
    ROCKS_ASSERT(source.data && source.binding);
    ROCKS_ASSERT(FindLive(handle) == nullptr);
    if (handle.IsNull()) {
        handle = AnimationCompositionHandle::Create();
    }

    auto created = UniquePtr<Instance>::TryMake(allocator_, allocator_, handle, source, notices_,
                                                inertialRequests_);
    if (!created) {
        return Result<AnimationCompositionHandle>::Failure(created.Error());
    }

    Instance& instance = *created.Value();
    if (auto started = instance.Start(settings, now_); !started) {
        return Result<AnimationCompositionHandle>::Failure(started.Error());
    }

    if (auto reserved = instances_.TryEnsureCapacity(instances_.Size() + 1); !reserved) {
        return Result<AnimationCompositionHandle>::Failure(reserved.Error());
    }

    // 끊을 재생의 통지와 새 재생의 Ended 자리다.
    if (auto reserved = notices_.Reserve(
            instances_.Size() * animation_composition_detail::NoticesPerChange + 1);
        !reserved) {
        return Result<AnimationCompositionHandle>::Failure(reserved.Error());
    }

    // 재생마다 그룹이 달라도 모자라지 않는다.
    if (auto reserved = inertialRequests_.Reserve(instances_.Size() + 1); !reserved) {
        return Result<AnimationCompositionHandle>::Failure(reserved.Error());
    }

    // 여기부터 실패하지 않는다. 블렌드 아웃 중인 재생을 이어받았으면 다른 재생을 끊지
    // 않는다(6.1절).
    if (instance.IsActive()) {
        for (const UniquePtr<Instance>& other : instances_) {
            const bool sameGroup =
                settings.stopOthersInGroup && other->Data().slotGroup == instance.Data().slotGroup;
            const bool bothMove = other->Data().hasRootMotion && instance.Data().hasRootMotion;
            // 로드를 오래 기다린 재생이 나중에 요청한 재생을 끊지 않는다(6.3절).
            const bool isEarlier = other->Handle().id < handle.id;
            if (isEarlier && !other->IsEnded() && (sameGroup || bothMove)) {
                other->Interrupt(instance.CurrentBlend(), now_);
            }
        }
    }

    instance.RequestInertialBlendIn();
    if (stage_ != Stage::Idle) {
        // 프레임 도중에 시작했으면 지금 시각부터 남은 시간을 함께 흐른다.
        instance.BeginFrame(now_, scope_);
    }

    notices_.HoldEnded();
    const auto added = instances_.TryPushBack(Move(created.Value()));
    ROCKS_ASSERT(added.IsOk());
    return Result<AnimationCompositionHandle>::Success(handle);
}

Result<void>
AnimationCompositionPlayer::Stop(AnimationCompositionHandle handle,
                                 const Optional<AnimationCompositionPlayBlend>& blendOut) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (blendOut && !animation_composition_detail::IsValidAnimationCompositionBlend(*blendOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    instance->Interrupt(blendOut ? *blendOut : instance->AssetBlendOut(), now_);
    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::StopGroup(
    Name slotGroup, const Optional<AnimationCompositionPlayBlend>& blendOut) noexcept {
    return StopMatching(slotGroup, blendOut);
}

Result<void> AnimationCompositionPlayer::StopAll(
    const Optional<AnimationCompositionPlayBlend>& blendOut) noexcept {
    return StopMatching(NullOpt, blendOut);
}

Result<void> AnimationCompositionPlayer::StopMatching(
    const Optional<Name>& slotGroup,
    const Optional<AnimationCompositionPlayBlend>& blendOut) noexcept {
    if (blendOut && !animation_composition_detail::IsValidAnimationCompositionBlend(*blendOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved =
            notices_.Reserve(instances_.Size() * animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    for (const UniquePtr<Instance>& instance : instances_) {
        if (!instance->IsEnded() && (!slotGroup || instance->Data().slotGroup == *slotGroup)) {
            instance->Interrupt(blendOut ? *blendOut : instance->AssetBlendOut(), now_);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::JumpToSection(AnimationCompositionHandle handle,
                                                       Name section) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    return instance->JumpToSection(section, now_);
}

Result<void> AnimationCompositionPlayer::SetNextSection(AnimationCompositionHandle handle,
                                                        Name section, Name next) noexcept {
    Instance* instance = FindLive(handle);
    return instance != nullptr ? instance->SetNextSection(section, next, now_)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> AnimationCompositionPlayer::SetPosition(AnimationCompositionHandle handle,
                                                     float seconds, bool fireEvents) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    return instance->SetPosition(seconds, fireEvents, now_);
}

Result<void> AnimationCompositionPlayer::SetPlayRate(AnimationCompositionHandle handle,
                                                     float rate) noexcept {
    Instance* instance = FindLive(handle);
    return instance != nullptr ? instance->SetPlayRate(rate)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> AnimationCompositionPlayer::SetPaused(AnimationCompositionHandle handle,
                                                   bool paused) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return instance->SetPaused(paused);
}

Result<void> AnimationCompositionPlayer::Follow(AnimationCompositionHandle handle,
                                                const AnimationCompositionPlayer& leaderPlayer,
                                                AnimationCompositionHandle leader) noexcept {
    Instance* instance = FindLive(handle);
    const Instance* source = leaderPlayer.FindLive(leader);
    if (instance == nullptr || source == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (instance == source) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (LeadsTo(leader, handle)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    return instance->Follow(*source, now_);
}

Result<void> AnimationCompositionPlayer::HoldForLeader(AnimationCompositionHandle handle,
                                                       AnimationCompositionHandle leader) noexcept {
    ROCKS_ASSERT(!leader.IsNull());
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (handle == leader) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    instance->HoldForLeader(leader);
    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::TakeLeaderPath(
    AnimationCompositionHandle handle, const AnimationCompositionPlayer& leaderPlayer) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 마지막 프레임에 끝난 leader의 구간도 가져간다.
    const Instance* source = leaderPlayer.FindAny(instance->Leader());
    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return instance->TakeLeaderPath(*source, now_);
}

Result<void> AnimationCompositionPlayer::StopFollowing(AnimationCompositionHandle handle) noexcept {
    Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    instance->StopFollowing(now_);
    return Result<void>::Success();
}

void AnimationCompositionPlayer::ForgetLeaderPaths() noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->ForgetLeaderPath();
    }
}

void AnimationCompositionPlayer::SealPaths() noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->SealPath();
    }
}

bool AnimationCompositionPlayer::LeadsTo(AnimationCompositionHandle from,
                                         AnimationCompositionHandle to) const noexcept {
    // 이미 있는 관계에는 고리가 없으므로 끝난다.
    for (const Instance* at = FindLive(from); at != nullptr; at = FindLive(at->Leader())) {
        if (at->Handle() == to) {
            return true;
        }
    }

    return false;
}

Optional<AnimationCompositionPlayStatus>
AnimationCompositionPlayer::Find(AnimationCompositionHandle handle) const noexcept {
    const Instance* instance = FindLive(handle);
    if (instance == nullptr) {
        return NullOpt;
    }

    return instance->Status(now_);
}

Result<void>
AnimationCompositionPlayer::CopyLinkOverrides(AnimationCompositionHandle handle,
                                              Array<AnimationCompositionLink>& out) const noexcept {
    const Instance* instance = FindLive(handle);
    return instance != nullptr ? instance->CopyLinkOverrides(out)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

AnimationCompositionHandle AnimationCompositionPlayer::Active(Name slotGroup) const noexcept {
    AnimationCompositionHandle active;
    for (const UniquePtr<Instance>& instance : instances_) {
        const bool isWanted = slotGroup.IsNone() || instance->Data().slotGroup == slotGroup;
        if (isWanted && instance->IsActive()) {
            active = instance->Handle();
        }
    }

    return active;
}

bool AnimationCompositionPlayer::IsIdle() const noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (!instance->IsEnded()) {
            return false;
        }
    }

    return true;
}

bool AnimationCompositionPlayer::HasRootMotion() const noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->Data().hasRootMotion) {
            return true;
        }
    }

    return false;
}

bool AnimationCompositionPlayer::HasActiveRootMotion() const noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->IsActive() && instance->Data().hasRootMotion) {
            return true;
        }
    }

    return false;
}

Result<void>
AnimationCompositionPlayer::BeginFrame(double delta,
                                       AnimationCompositionRootMotionScope scope) noexcept {
    ROCKS_ASSERT(stage_ == Stage::Idle);
    ROCKS_ASSERT(math::IsFinite(delta) && delta >= 0.0);
    // 아래가 실패하면 이 프레임에는 아무것도 지나가지 않는다.
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->ForgetSyncRanges();
    }

    // 끝난 재생의 이벤트는 앞 프레임에 모두 꺼내 갔다.
    usize kept = 0;
    for (usize index = 0; index < instances_.Size(); ++index) {
        if (instances_[index]->IsEnded()) {
            continue;
        }

        if (kept != index) {
            instances_[kept] = Move(instances_[index]);
        }

        ++kept;
    }

    // 원소를 지우는 일은 실패하지 않는다.
    if (kept != instances_.Size()) {
        (void)instances_.TryRemoveAt(kept, instances_.Size() - kept);
    }

    // 프레임 하나에 흔히 나오는 통지의 자리다(BlendedIn, BlendingOut, SectionChanged).
    constexpr usize NoticesPerFrame = 3;
    if (auto reserved = notices_.Reserve(instances_.Size() * NoticesPerFrame); !reserved) {
        return reserved;
    }

    for (const UniquePtr<Instance>& instance : instances_) {
        instance->BeginFrame(now_, scope);
    }

    scope_ = scope;
    failure_ = ErrorCode::None;
    stationarySteps_ = 0;
    frameEnd_ = now_ + delta;
    stage_ = Stage::Advancing;
    return Result<void>::Success();
}

bool AnimationCompositionPlayer::NextImmediateEvent(AnimationCompositionEvent& out) noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->FinishHandling();
    }

    while (true) {
        for (const UniquePtr<Instance>& instance : instances_) {
            if (instance->PopFire(out)) {
                return true;
            }
        }

        if (stage_ == Stage::Advancing) {
            Step();
        } else if (stage_ == Stage::Following) {
            StepFollower();
        } else {
            return false;
        }
    }
}

void AnimationCompositionPlayer::StepFollower() noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (!instance->HasPathLeft()) {
            continue;
        }

        Instance* leader = FindAny(instance->Leader());
        if (leader != nullptr && leader->HasPathLeft()) {
            // leader가 먼저다. 관계에 고리가 없으므로 먼저 갈 것이 늘 있다.
            continue;
        }

        if (!instance->IsPathStarted()) {
            instance->BeginPath(frameEnd_);
            if (leader != nullptr) {
                leader->SealPath();
                RecordFailure(instance->TakeLeaderPath(*leader, frameEnd_));
            }
        }

        RecordFailure(instance->StepPath());
        return;
    }

    stage_ = Stage::Advanced;
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->QueueTicks();
    }
}

void AnimationCompositionPlayer::Step() noexcept {
    // 가장 이른 즉시 이벤트의 시각을 찾는다. 처리기가 다른 재생도 바꿀 수 있어 매번 다시 찾는다.
    double time = frameEnd_;
    bool found = false;
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->IsFollowing()) {
            continue;
        }

        RecordFailure(instance->FindMoment(frameEnd_));
        if (instance->HasMoment()) {
            found = true;
            time = math::Min(time, instance->MomentTime());
        }
    }

    // 경과 시간을 시각으로 바꾸며 생긴 반올림으로 되돌아가지 않게 한다.
    time = math::Max(time, now_);
    stationarySteps_ = found && time == now_ ? stationarySteps_ + 1 : 0;
    if (stationarySteps_ > animation_composition_detail::MaxAnimationCompositionStationarySteps) {
        Log::Error(animation_composition_detail::LogAnimationCompositionPlayer,
                   "Immediate animation composition events ran more than {Limit} times without any "
                   "time passing; the rest of the frame time is dropped",
                   animation_composition_detail::MaxAnimationCompositionStationarySteps);
        for (const UniquePtr<Instance>& instance : instances_) {
            instance->Freeze();
        }

        time = frameEnd_;
        found = false;
    }

    for (const UniquePtr<Instance>& instance : instances_) {
        // 따르는 재생은 나머지가 프레임의 끝에 간 뒤에 진행한다(6.12.2절).
        if (instance->IsFollowing()) {
            continue;
        }

        // time까지만 가도 위치로는 이벤트에 닿을 수 있다. 그냥 지나가면 다음에 찾지 못한다(6.8절).
        if (instance->HasMoment() && instance->MomentTime() > time) {
            RecordFailure(instance->FindMoment(time));
        }

        RecordFailure(instance->HasMoment() ? instance->Arrive(time) : instance->AdvanceTo(time));
    }

    now_ = time;
    if (found) {
        return;
    }

    stage_ = Stage::Following;
}

Result<void> AnimationCompositionPlayer::EndFrame(const ClipEventFilterContext& context,
                                                  RandomStream& random) noexcept {
    // 처리기가 EndAll을 불렀으면 프레임은 이미 끝났다.
    if (stage_ == Stage::Idle) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(stage_ == Stage::Advanced);
    for (const UniquePtr<Instance>& instance : instances_) {
        RecordFailure(instance->EndFrame(context, now_, random));
        instance->SealPath();
    }

    stage_ = Stage::Idle;
    return failure_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure_);
}

bool AnimationCompositionPlayer::NextEvent(AnimationCompositionEvent& out) noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->PopEvent(out)) {
            return true;
        }
    }

    return false;
}

bool AnimationCompositionPlayer::NextNotice(AnimationCompositionNotice& out) noexcept {
    return notices_.Pop(out);
}

Result<void>
AnimationCompositionPlayer::CollectSlot(Name slot,
                                        Array<AnimationSlotPlayback>& out) const noexcept {
    out.Clear();
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->IsEnded()) {
            continue;
        }

        const AnimationCompositionPosition position = instance->Position();
        const Array<AnimationCompositionTrack>& tracks = instance->Data().tracks;
        for (uint32 track = 0; track < tracks.Size(); ++track) {
            if (tracks[track].slot != slot) {
                continue;
            }

            AnimationSlotPlayback entry;
            entry.composition = &instance->Data();
            entry.binding = instance->Source().binding.Get();
            entry.track = track;
            entry.position = position.position;
            entry.atSectionEnd = instance->IsAtSectionEnd(position);
            instance->WriteBlend(now_, entry);
            entry.handle = instance->Handle();
            if (auto added = out.TryPushBack(entry); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::SnapshotSlot(Name slot,
                                                      AnimationSlotSnapshot& out) const noexcept {
    out.Clear();
    auto taken = CollectSlot(slot, out.playbacks);
    if (taken) {
        taken = ShareSources(out);
    }

    if (!taken) {
        out.Clear();
    }

    return taken;
}

Result<void> AnimationCompositionPlayer::ShareSources(AnimationSlotSnapshot& out) const noexcept {
    for (const AnimationSlotPlayback& playback : out.playbacks) {
        const Instance& instance = *FindLive(playback.handle);
        if (auto shared = out.sources.TryPushBack(instance.Source()); !shared) {
            return shared;
        }

        if (playback.blendSteps.IsEmpty()) {
            continue;
        }

        if (auto shared = instance.ShareBlendCurves(out.curves); !shared) {
            return shared;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::CollectSources(
    Array<AnimationCompositionPlaySource>& out) const noexcept {
    out.Clear();
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->IsEnded()) {
            continue;
        }

        if (auto added = out.TryPushBack(instance->Source()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<AnimationCompositionPlaySource>
AnimationCompositionPlayer::FindSource(AnimationCompositionHandle handle) const noexcept {
    const Instance* const instance = FindLive(handle);
    return instance != nullptr ? Optional<AnimationCompositionPlaySource>(instance->Source())
                               : Optional<AnimationCompositionPlaySource>();
}

Result<void>
AnimationCompositionPlayer::CollectHandles(Array<AnimationCompositionHandle>& out) const noexcept {
    out.Clear();
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->IsEnded()) {
            continue;
        }

        if (auto added = out.TryPushBack(instance->Handle()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::CollectSyncSources(
    Array<AnimationCompositionSyncSource>& out) const noexcept {
    out.Clear();
    for (const UniquePtr<Instance>& instance : instances_) {
        const Optional<AnimationCompositionSyncSource> source = instance->SyncSource(now_);
        if (!source) {
            continue;
        }

        if (auto added = out.TryPushBack(*source); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<Transform3f>
AnimationCompositionPlayer::RootMotion(AnimationCompositionHandle handle) const noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->Handle() == handle) {
            return instance->RootMotion();
        }
    }

    return NullOpt;
}

Optional<Transform3f> AnimationCompositionPlayer::CombinedRootMotion() const noexcept {
    RootMotionAccumulator combined;
    for (const UniquePtr<Instance>& instance : instances_) {
        if (const Optional<Transform3f> motion = instance->RootMotion(); motion) {
            combined.Accumulate(*motion);
        }
    }

    return combined.HasRootMotion() ? Optional<Transform3f>(combined.Transform()) : NullOpt;
}

void AnimationCompositionPlayer::CollectRootMotionSources(
    AnimationCompositionRootMotionSourceList& out) noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        const Optional<Transform3f> motion = instance->RootMotion();
        if (!motion) {
            continue;
        }

        const auto added = out.TryAppend(instance->Handle(), instance->Source(),
                                         instance->MotionRanges(), instance->IsActive(), *motion);
        if (!added) {
            instance->DropRootMotion(added.Error());
        }
    }
}

void AnimationCompositionPlayer::EndAll() noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        instance->EndNow(now_);
    }

    stage_ = Stage::Idle;
}

AnimationCompositionPlayer::Instance*
AnimationCompositionPlayer::FindLive(AnimationCompositionHandle handle) const noexcept {
    Instance* instance = FindAny(handle);
    return instance != nullptr && !instance->IsEnded() ? instance : nullptr;
}

AnimationCompositionPlayer::Instance*
AnimationCompositionPlayer::FindAny(AnimationCompositionHandle handle) const noexcept {
    for (const UniquePtr<Instance>& instance : instances_) {
        if (instance->Handle() == handle) {
            return instance.Get();
        }
    }

    return nullptr;
}

void AnimationCompositionPlayer::RecordFailure(const Result<void>& result) noexcept {
    if (!result && failure_ == ErrorCode::None) {
        failure_ = result.Error();
    }
}

} // namespace rocks
