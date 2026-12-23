#include "AnimationCompositionPlayback.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace animation_composition_detail {

// 조작 하나가 재생마다 낼 수 있는 통지의 수다(BlendedIn, 그리고 BlendingOut이나 SectionChanged).
constexpr usize NoticesPerChange = 2;

} // namespace animation_composition_detail

AnimationCompositionPlayer::AnimationCompositionPlayer(Allocator& allocator) noexcept
    : allocator_(allocator), playbacks_(allocator), notices_(allocator) {
}

AnimationCompositionPlayer::~AnimationCompositionPlayer() noexcept = default;

Result<AnimationCompositionHandle>
AnimationCompositionPlayer::Play(const AnimationCompositionPlaybackSource& source,
                                 const AnimationCompositionPlaybackSettings& settings,
                                 AnimationCompositionHandle handle) noexcept {
    ROCKS_ASSERT(source.data && source.binding);
    ROCKS_ASSERT(FindLive(handle) == nullptr);
    if (handle.IsNull()) {
        handle = AnimationCompositionHandle::Create();
    }

    auto created = UniquePtr<Playback>::TryMake(allocator_, allocator_, handle, source, notices_);
    if (!created) {
        return Result<AnimationCompositionHandle>::Failure(created.Error());
    }

    Playback& playback = *created.Value();
    if (auto started = playback.Start(settings, now_); !started) {
        return Result<AnimationCompositionHandle>::Failure(started.Error());
    }

    if (auto reserved = playbacks_.TryEnsureCapacity(playbacks_.Size() + 1); !reserved) {
        return Result<AnimationCompositionHandle>::Failure(reserved.Error());
    }

    // 끊을 재생의 통지와 새 재생의 Ended 자리다.
    if (auto reserved = notices_.Reserve(
            playbacks_.Size() * animation_composition_detail::NoticesPerChange + 1);
        !reserved) {
        return Result<AnimationCompositionHandle>::Failure(reserved.Error());
    }

    // 여기부터 실패하지 않는다. 블렌드 아웃 중인 재생을 이어받았으면 다른 재생을 끊지
    // 않는다(6.1절).
    if (playback.IsActive()) {
        for (const UniquePtr<Playback>& other : playbacks_) {
            const bool sameGroup =
                settings.stopOthersInGroup && other->Data().slotGroup == playback.Data().slotGroup;
            const bool bothMove = other->Data().hasRootMotion && playback.Data().hasRootMotion;
            if (!other->IsEnded() && (sameGroup || bothMove)) {
                other->Interrupt(playback.CurrentBlend(), now_);
            }
        }
    }

    if (stage_ != Stage::Idle) {
        // 프레임 도중에 시작했으면 지금 시각부터 남은 시간을 함께 흐른다.
        playback.BeginFrame(now_, scope_);
    }

    notices_.HoldEnded();
    const auto added = playbacks_.TryPushBack(Move(created).Value());
    ROCKS_ASSERT(added.IsOk());
    return Result<AnimationCompositionHandle>::Success(handle);
}

Result<void>
AnimationCompositionPlayer::Stop(AnimationCompositionHandle handle,
                                 const Optional<AnimationCompositionBlend>& blendOut) noexcept {
    Playback* playback = FindLive(handle);
    if (playback == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (blendOut && !animation_composition_detail::IsValidAnimationCompositionBlend(*blendOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    playback->Interrupt(blendOut ? *blendOut : playback->AssetBlendOut(), now_);
    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::StopGroup(
    Name slotGroup, const Optional<AnimationCompositionBlend>& blendOut) noexcept {
    return StopMatching(slotGroup, blendOut);
}

Result<void>
AnimationCompositionPlayer::StopAll(const Optional<AnimationCompositionBlend>& blendOut) noexcept {
    return StopMatching(NullOpt, blendOut);
}

Result<void> AnimationCompositionPlayer::StopMatching(
    const Optional<Name>& slotGroup, const Optional<AnimationCompositionBlend>& blendOut) noexcept {
    if (blendOut && !animation_composition_detail::IsValidAnimationCompositionBlend(*blendOut)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved =
            notices_.Reserve(playbacks_.Size() * animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (!playback->IsEnded() && (!slotGroup || playback->Data().slotGroup == *slotGroup)) {
            playback->Interrupt(blendOut ? *blendOut : playback->AssetBlendOut(), now_);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPlayer::JumpToSection(AnimationCompositionHandle handle,
                                                       Name section) noexcept {
    Playback* playback = FindLive(handle);
    if (playback == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = notices_.Reserve(animation_composition_detail::NoticesPerChange);
        !reserved) {
        return reserved;
    }

    return playback->JumpToSection(section, now_);
}

Result<void> AnimationCompositionPlayer::SetNextSection(AnimationCompositionHandle handle,
                                                        Name section, Name next) noexcept {
    Playback* playback = FindLive(handle);
    return playback != nullptr ? playback->SetNextSection(section, next, now_)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> AnimationCompositionPlayer::SetPosition(AnimationCompositionHandle handle,
                                                     float seconds, bool fireEvents) noexcept {
    Playback* playback = FindLive(handle);
    return playback != nullptr ? playback->SetPosition(seconds, fireEvents, now_)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> AnimationCompositionPlayer::SetPlayRate(AnimationCompositionHandle handle,
                                                     float rate) noexcept {
    Playback* playback = FindLive(handle);
    return playback != nullptr ? playback->SetPlayRate(rate)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> AnimationCompositionPlayer::SetPaused(AnimationCompositionHandle handle,
                                                   bool paused) noexcept {
    Playback* playback = FindLive(handle);
    if (playback == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    playback->SetPaused(paused);
    return Result<void>::Success();
}

Optional<AnimationCompositionPlaybackStatus>
AnimationCompositionPlayer::Find(AnimationCompositionHandle handle) const noexcept {
    const Playback* playback = FindLive(handle);
    if (playback == nullptr) {
        return NullOpt;
    }

    return playback->Status(now_);
}

Result<void>
AnimationCompositionPlayer::CopyLinkOverrides(AnimationCompositionHandle handle,
                                              Array<AnimationCompositionLink>& out) const noexcept {
    const Playback* playback = FindLive(handle);
    return playback != nullptr ? playback->CopyLinkOverrides(out)
                               : Result<void>::Failure(ErrorCode::StaleHandle);
}

AnimationCompositionHandle AnimationCompositionPlayer::Active(Name slotGroup) const noexcept {
    AnimationCompositionHandle active;
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (playback->IsActive() && playback->Data().slotGroup == slotGroup) {
            active = playback->Handle();
        }
    }

    return active;
}

bool AnimationCompositionPlayer::IsIdle() const noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (!playback->IsEnded()) {
            return false;
        }
    }

    return true;
}

Result<void>
AnimationCompositionPlayer::BeginFrame(double delta,
                                       AnimationCompositionRootMotionScope scope) noexcept {
    ROCKS_ASSERT(stage_ == Stage::Idle);
    ROCKS_ASSERT(math::IsFinite(delta) && delta >= 0.0);
    // 끝난 재생의 이벤트는 앞 프레임에 모두 꺼내 갔다.
    usize kept = 0;
    for (usize index = 0; index < playbacks_.Size(); ++index) {
        if (playbacks_[index]->IsEnded()) {
            continue;
        }

        if (kept != index) {
            playbacks_[kept] = Move(playbacks_[index]);
        }

        ++kept;
    }

    // 원소를 지우는 일은 실패하지 않는다.
    if (kept != playbacks_.Size()) {
        (void)playbacks_.TryRemoveAt(kept, playbacks_.Size() - kept);
    }

    // 프레임 하나에 흔히 나오는 통지의 자리다(BlendedIn, BlendingOut, SectionChanged).
    constexpr usize NoticesPerFrame = 3;
    if (auto reserved = notices_.Reserve(playbacks_.Size() * NoticesPerFrame); !reserved) {
        return reserved;
    }

    for (const UniquePtr<Playback>& playback : playbacks_) {
        playback->BeginFrame(now_, scope);
    }

    scope_ = scope;
    failure_ = ErrorCode::None;
    frameEnd_ = now_ + delta;
    stage_ = Stage::Advancing;
    return Result<void>::Success();
}

bool AnimationCompositionPlayer::NextImmediateEvent(AnimationCompositionEvent& out) noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        playback->FinishHandling();
    }

    while (true) {
        for (const UniquePtr<Playback>& playback : playbacks_) {
            if (playback->PopFire(out)) {
                return true;
            }
        }

        if (stage_ != Stage::Advancing) {
            return false;
        }

        Step();
    }
}

void AnimationCompositionPlayer::Step() noexcept {
    // 가장 이른 즉시 이벤트의 시각을 찾는다. 처리기가 다른 재생도 바꿀 수 있어 매번 다시 찾는다.
    double time = frameEnd_;
    bool found = false;
    for (const UniquePtr<Playback>& playback : playbacks_) {
        RecordFailure(playback->FindMoment(frameEnd_));
        if (playback->HasMoment()) {
            found = true;
            time = math::Min(time, playback->MomentTime());
        }
    }

    // 경과 시간을 시각으로 바꾸며 생긴 반올림으로 되돌아가지 않게 한다.
    time = math::Max(time, now_);
    for (const UniquePtr<Playback>& playback : playbacks_) {
        const bool arrives = playback->HasMoment() && playback->MomentTime() <= time;
        RecordFailure(arrives ? playback->Arrive() : playback->AdvanceTo(time));
    }

    now_ = time;
    if (found) {
        return;
    }

    stage_ = Stage::Advanced;
    for (const UniquePtr<Playback>& playback : playbacks_) {
        playback->QueueTicks();
    }
}

Result<void> AnimationCompositionPlayer::EndFrame(const ClipEventFilterContext& context,
                                                  RandomStream& random) noexcept {
    // 처리기가 EndAll을 불렀으면 프레임은 이미 끝났다.
    if (stage_ == Stage::Idle) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(stage_ == Stage::Advanced);
    for (const UniquePtr<Playback>& playback : playbacks_) {
        RecordFailure(playback->EndFrame(context, now_, random));
    }

    stage_ = Stage::Idle;
    return failure_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure_);
}

bool AnimationCompositionPlayer::NextEvent(AnimationCompositionEvent& out) noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (playback->PopEvent(out)) {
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
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (playback->IsEnded()) {
            continue;
        }

        const AnimationCompositionPosition position = playback->Position();
        const Array<AnimationCompositionTrack>& tracks = playback->Data().tracks;
        for (uint32 track = 0; track < tracks.Size(); ++track) {
            if (tracks[track].slot != slot) {
                continue;
            }

            AnimationSlotPlayback entry;
            entry.composition = &playback->Data();
            entry.binding = playback->Source().binding.Get();
            entry.track = track;
            entry.position = position.position;
            entry.atSectionEnd = playback->IsAtSectionEnd(position);
            entry.weight = playback->WeightAt(now_);
            if (auto added = out.TryPushBack(entry); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Transform3f
AnimationCompositionPlayer::RootMotion(AnimationCompositionHandle handle) const noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (playback->Handle() == handle) {
            return playback->RootMotion();
        }
    }

    return Transform3f::Identity();
}

void AnimationCompositionPlayer::EndAll() noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        playback->EndNow(now_);
    }

    stage_ = Stage::Idle;
}

AnimationCompositionPlayer::Playback*
AnimationCompositionPlayer::FindLive(AnimationCompositionHandle handle) const noexcept {
    for (const UniquePtr<Playback>& playback : playbacks_) {
        if (playback->Handle() == handle && !playback->IsEnded()) {
            return playback.Get();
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
