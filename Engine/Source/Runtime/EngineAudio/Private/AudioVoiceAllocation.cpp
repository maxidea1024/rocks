#include "AudioDeviceContext.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// voice 배정이다(Docs/Design/AudioSystem 3.41.1절, UE FAudioDevice::GetSortedActiveWaveInstances
// 대응). 묶음마다 살아 있는 재생의 들리는 크기 v와 볼륨 가중 우선순위 W를 계산하고, 무음 컬링 뒤
// W 내림차순(동률은 먼저 수락한 쪽)으로 audio.voices.max까지 voice를 준다.
namespace rocks {

namespace {

void RemoveSlot(Array<uint32>& values, uint32 value) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == value) {
            (void)values.TryRemoveAt(index);
            return;
        }
    }
}

// loop 구간 [begin, end)다(둘 다 0이면 clip 전체).
void EffectiveLoop(const SoundPlayable& playable, uint32& begin, uint32& end) noexcept {
    const bool wholeClip = playable.loopBegin == 0 && playable.loopEnd == 0;
    begin = wholeClip ? 0 : playable.loopBegin;
    end = wholeClip ? playable.FrameCount() : playable.loopEnd;
}

// voice를 잃어도 재생이 남는다(loop, 또는 remainActive one-shot — 3.41.1절).
bool KeepsWithoutVoice(const SoundPlayable& playable, bool remainActive) noexcept {
    return playable.looping || remainActive;
}

} // namespace

bool AudioDeviceContext::IsAudible(const Record& record, bool shortSound) const noexcept {
    const SoundPlayable& playable = *record.sound.Get();
    // NonSpatial 배치·감쇠 없음·PlayWhenSilent(허용될 때)는 늘 들린다(UE IsInAudibleRange
    // — 3.41.3절). 자막을 보일 재생도 그렇다(UE SoundIsAudible — 3.59.3절).
    if (record.subtitled || !record.spatialized ||
        (playable.virtualizationMode == SoundVirtualizationMode::PlayWhenSilent &&
         (virtual_.allowPlayWhenSilent || shortSound))) {
        return true;
    }

    // 짧은 소리 판정은 focus 거리 배수가 하나라도 1이 아니면 늘 들린다(UE AD 6362–6375).
    const SoundAttenuation& attenuation = *AttenuationOf(record);
    if (shortSound &&
        (attenuation.focusDistanceScale != 1.0f || attenuation.nonFocusDistanceScale != 1.0f ||
         focus_.focusDistanceScale != 1.0f || focus_.nonFocusDistanceScale != 1.0f)) {
        return true;
    }

    const ControlScene& scene = scenes_[record.scene];
    return IsWithinAudibleRange(attenuation, scene.listener.DistancePosition(),
                                SourcePositionOf(record), virtual_.maxWorldDistance,
                                shortSound ? 1.0f : record.focus.distance);
}

void AudioDeviceContext::AdvanceCursor(Record& record, uint64 now, bool voiced) noexcept {
    // 논리 커서: 실효 pitch × rate 비로 진행하고 loop 구간에서 감는다(UE PlaybackTime). voice가
    // 있으면 mix 시계에서 믹서가 읽지 않은 누적을 빼고(일시정지 fade 동안 더 읽은 만큼도 맞다),
    // 없으면 record 시계로 진행한다(3.44.6절).
    const uint64 until = voiced ? now : RecordNow(record, now);
    if (until <= record.cursorMixFrame) {
        return;
    }

    uint64 elapsed = until - record.cursorMixFrame;
    if (voiced && record.voicePaused) {
        uint64 unread = 0;
        if (!VoiceUnreadAt(record.voice, now, unread)) {
            // 찢어진 읽기다: 이번 묶음은 진행하지 않고 다음 묶음에 따라잡는다(0으로 보면 그 구간을
            // 읽은 것으로 적분해 커서가 영구히 앞선다).
            ++stats_.cursorUnreadRetries;
            return;
        }

        // 이번 구간보다 많이 건너뛴 누적(Thread 렌더가 앞서 게시)은 다음 묶음으로 넘긴다.
        const uint64 skipped = unread > record.cursorUnread ? unread - record.cursorUnread : 0;
        const uint64 consumed = skipped < elapsed ? skipped : elapsed;
        record.cursorUnread += consumed;
        elapsed -= consumed;
    }

    const SoundPlayable& playable = *record.sound.Get();
    const double mixRate = static_cast<double>(mixer_.Config().sampleRate);
    const double pitch = static_cast<double>(EffectivePitch(record, RecordNow(record, now)));
    record.cursor +=
        static_cast<double>(elapsed) * pitch * static_cast<double>(playable.SampleRate()) / mixRate;
    record.cursorMixFrame = until;
    if (playable.looping) {
        uint32 loopBegin = 0;
        uint32 loopEnd = 0;
        EffectiveLoop(playable, loopBegin, loopEnd);
        if (record.cursor >= static_cast<double>(loopEnd)) {
            const double length = static_cast<double>(loopEnd - loopBegin);
            record.cursor = static_cast<double>(loopBegin) +
                            math::Fmod(record.cursor - static_cast<double>(loopEnd), length);
        }
    }
}

bool AudioDeviceContext::VoiceUnreadAt(audio::AudioVoiceHandle voice, uint64 now,
                                       uint64& unread) const noexcept {
    unread = 0;
    auto queried = mixer_.QueryVoice(voice);
    if (!queried) {
        return true;
    }

    if (queried.Value().unreadReadFailed) {
        return false;
    }

    if (queried.Value().unreadAsOfFrame == audio::UnsetMixFrame) {
        return true;
    }

    // 게시값은 블록 끝 기준이다. now가 그 뒤면 Paused 동안의 frame을 더하고, Thread 렌더가 앞서
    // 게시했으면 그만큼 뺀다(3.44.6절).
    const audio::AudioVoiceStatus& status = queried.Value();
    if (status.unreadAsOfFrame <= now) {
        unread = status.unreadFrames + (status.pausedAtAsOf ? now - status.unreadAsOfFrame : 0);
        return true;
    }

    const uint64 ahead = status.pausedAtAsOf ? status.unreadAsOfFrame - now : 0;
    unread = status.unreadFrames > ahead ? status.unreadFrames - ahead : 0;
    return true;
}

void AudioDeviceContext::UpdateEstimates(ControlBatch& batch, uint64 now) noexcept {
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        // 확정 전 박자 재생은 시작 전이라 커서·재생 시간이 멈춰 있다(3.52.4절).
        if (record.state == RecordState::Inactive || record.state == RecordState::BeatPending) {
            continue;
        }

        const SoundPlayable& playable = *record.sound.Get();
        if (!record.cursorRunning) {
            // 시작 전 커서 기준은 record 시계다(3.44.3절 표 — 풀 때 민다).
            record.cursorMixFrame = RecordNow(record, now);
        } else {
            AdvanceCursor(record, now, record.state == RecordState::Submitted && record.started);
        }

        // voice 없이 남은 one-shot(remainActive)이 논리 커서로 끝까지 갔다(시작한 적이 없으면 끝
        // frame이 없다 — 3.41.1절).
        if (!playable.looping && record.state == RecordState::Voiceless &&
            record.cursor >= static_cast<double>(playable.FrameCount())) {
            EndVoiceless(slot, PlaybackEndReason::NaturalEnd, batch);
            continue;
        }

        // 재생 시간(UE PlaybackTime — 감기지 않는 pitch 보정 경과, StopOldest)은 모든 상태에서
        // 진행한다. record 시계다(일시정지 중 멈춤 — 3.44.3절).
        const uint64 at = RecordNow(record, now);
        if (at > record.playbackMixFrame) {
            const double pitch = static_cast<double>(EffectivePitch(record, at));
            const double elapsed = static_cast<double>(at - record.playbackMixFrame) * pitch;
            record.playbackTime += elapsed;
            if (record.state == RecordState::Submitted && record.started) {
                record.voicedTime += elapsed;
            }

            record.playbackMixFrame = at;
        }

        record.unscaledEstimate = UnscaledEstimate(record, now);
    }
}

float AudioDeviceContext::UnscaledEstimate(const Record& record, uint64 now) const noexcept {
    // 동시 발음 scale을 빼기 전의 들리는 크기다(3.41.1절 v — 사용자·사운드 볼륨 × 감쇠 × focus
    // 볼륨).
    const SoundPlayable& playable = *record.sound.Get();
    const float stereo =
        playable.normalizeStereo && playable.ChannelCount() == 2 ? StereoNormalizationGain : 1.0f;
    const uint64 at = RecordNow(record, now);
    return record.volume.At(at) * record.fader.At(at) * playable.volume * stereo *
           record.categoryValues.volume * ModulatedEstimateScale(record) *
           record.spatial.attenuationGain * record.focus.volume * record.occlusionVolume.At(at);
}

float AudioDeviceContext::EffectivePitch(const Record& record, uint64 frame) const noexcept {
    // 고정 rate 생성기(마이크 입력 — 3.57.45.4절)는 늘 1배속이다.
    const SoundPlayable& playable = *record.sound.Get();
    if (playable.generator && playable.generator->FixedRate()) {
        return 1.0f;
    }

    return ClampVoicePitch(record.pitch.At(frame) * record.sound.Get()->pitch *
                           record.categoryValues.pitch * record.modulation.pitch);
}

float AudioDeviceContext::ConcurrencyPriorityOf(const Record& record) noexcept {
    // UE GetConcurrencyPriority(AS 433–443): always-play면 + MAX_SOUND_PRIORITY + 1.
    return record.alwaysPlay ? record.concurrencyPriority + AlwaysPlayConcurrencyOffset
                             : record.concurrencyPriority;
}

void AudioDeviceContext::UpdateWeights(uint64 now) noexcept {
    // 동시 발음 갱신(cull·순위) 뒤에 scale·v·W를 정한다(같은 묶음의 새 재생도 첫 묶음부터 제 scale
    // — 3.41.4절).
    for (Record& record : records_) {
        if (record.state == RecordState::Inactive) {
            continue;
        }

        // 동시 발음 scale은 그룹 scale의 곱이다(MinConcurrencyVolumeScale 이하는 0 — 3.41.2절).
        float scale = 1.0f;
        for (uint32 index = 0; index < record.linkCount; ++index) {
            const float value = record.links[index].scale.At(now);
            scale *= value <= MinConcurrencyVolumeScale ? 0.0f : value;
        }

        if (scale != record.concurrencyScale) {
            record.concurrencyScale = scale;
            record.paramsDirty = true;
        }

        const SoundPlayable& playable = *record.sound.Get();
        record.estimate = record.unscaledEstimate * record.concurrencyScale;
        // UE FWaveInstance::GetVolumeWeightedPriority(Audio.cpp:1328–1359).
        // always-play는 볼륨 가중·정지 강등 없이 맨 앞이다(UE SW 3846–3850, Audio.cpp:1330–1334
        // — 3.43.4절).
        if (record.alwaysPlay) {
            record.weight = AlwaysPlayWeight;
        } else if (record.estimate > 0.0f) {
            record.weight = playable.bypassVolumeScaleForPriority
                                ? record.voicePriority
                                : record.estimate * record.voicePriority;
        } else {
            record.weight = record.voicePriority - InaudibleWeightOffset;
        }
    }
}

void AudioDeviceContext::AssignVoices(ControlBatch& batch, uint64 now) noexcept {
    TrimTails();
    candidates_.Clear();
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        // 정지·steal fade 중이거나 꼬리만 나는 재생은 경쟁하지 않고 voice를 끝까지 쥔다. 가상
        // 재생은 후보가 아니다.
        if (record.state == RecordState::Inactive || record.state == RecordState::Virtual ||
            record.state == RecordState::BeatPending || record.stopRequested ||
            record.sourceEnded) {
            continue;
        }

        const SoundPlayable& playable = *record.sound.Get();
        const uint64 at = RecordNow(record, now);
        // 올라가는 중인 재생과 끝낼 시각이 정해진 재생은 작아도 컬링하지 않는다.
        const bool exempt =
            record.subtitled || record.volume.IsRising(at) || record.fader.IsRising(at) ||
            record.fadeEndFrame != NoFadeFrame ||
            (playable.virtualizationMode == SoundVirtualizationMode::PlayWhenSilent &&
             virtual_.allowPlayWhenSilent);
        if (record.estimate <= SilentVolumeThreshold && !exempt) {
            HandleSilent(slot, batch, now);
            continue;
        }

        ROCKS_ASSERT(candidates_.Size() < candidates_.Capacity());
        (void)candidates_.TryPushBack(VoiceCandidate{slot, record.weight, record.sequence});
    }

    algo::Sort(Span<VoiceCandidate>(candidates_.Data(), candidates_.Size()),
               [](const VoiceCandidate& left, const VoiceCandidate& right) noexcept {
                   if (left.weight != right.weight) {
                       return left.weight > right.weight;
                   }

                   return left.sequence < right.sequence;
               });

    // 상한 밖을 먼저 처리한다(Deferred voice를 바로 놓아 자리 안 재생의 voice 여유를 늘린다).
    for (usize rank = activeVoiceLimit_; rank < candidates_.Size(); ++rank) {
        DropVoice(candidates_[rank].slot, batch, now);
    }

    const usize inside =
        candidates_.Size() < activeVoiceLimit_ ? candidates_.Size() : activeVoiceLimit_;
    for (usize rank = 0; rank < inside; ++rank) {
        const uint32 slot = candidates_[rank].slot;
        // 자리를 받았는데 voice가 없으면 시작한다. 실패한 자리를 다음 순위가 받지 않는다(UE).
        // 일시정지된 재생은 자리를 차지하되 시작하지 않는다(UE AD 4570 — 3.44.4절).
        if (records_[slot].state == RecordState::Voiceless && !records_[slot].paused) {
            const StartOutcome outcome = StartVoice(slot, now);
            if (outcome != StartOutcome::Started) {
                OnStartFailure(slot, outcome, batch);
            }
        }
    }
}

void AudioDeviceContext::HandleSilent(uint32 slot, ControlBatch& batch, uint64 now) noexcept {
    Record& record = records_[slot];
    const bool keep = KeepsWithoutVoice(*record.sound.Get(), record.remainActive);
    switch (record.state) {
    case RecordState::Voiceless:
        if (!keep) {
            ++stats_.inaudibleEnds;
            EndVoiceless(slot, PlaybackEndReason::Inaudible, batch);
        }

        break;
    case RecordState::Deferred:
        ReleaseDeferredVoice(slot, now);
        if (!keep) {
            ++stats_.inaudibleEnds;
            EndVoiceless(slot, PlaybackEndReason::Inaudible, batch);
        }

        break;
    case RecordState::Submitted:
        if (keep) {
            DetachVoice(slot, batch, now);
        } else {
            ++stats_.inaudibleEnds;
            RequestStop(record, audio::DefaultStopFadeFrames, PlaybackEndReason::Inaudible);
        }

        break;
    case RecordState::Virtual:
    case RecordState::Inactive:
    case RecordState::BeatPending:
        break;
    }
}

void AudioDeviceContext::NoteSubtitles(uint32 slot, ControlBatch& batch) noexcept {
    Record& record = records_[slot];
    if (!record.subtitled || record.subtitlesNoted || record.everStarted || record.paused) {
        return;
    }

    // 칸은 재생 수만큼 미리 잡았다(재생마다 한 번).
    record.subtitlesNoted = true;
    ROCKS_ASSERT(batch.subtitleStarts.Size() < batch.subtitleStarts.Capacity());
    (void)batch.subtitleStarts.TryPushBack(PlaybackHandle{slot, record.generation});
}

void AudioDeviceContext::DropVoice(uint32 slot, ControlBatch& batch, uint64 now) noexcept {
    Record& record = records_[slot];
    const bool keep = KeepsWithoutVoice(*record.sound.Get(), record.remainActive);
    switch (record.state) {
    case RecordState::Voiceless:
        // voice 없는 one-shot은 아직 시작하지 못한 재생뿐이다(이번 묶음에 수락했거나, 기본 버스
        // plan을 기다렸다 — 3.45.8절).
        if (!keep) {
            ++stats_.voiceLimitRejects;
            EndVoiceless(slot, PlaybackEndReason::VoiceLimit, batch);
        } else {
            NoteSubtitles(slot, batch);
        }

        break;
    case RecordState::Deferred:
        // 아직 보내지 못한 Play다: 준비를 버리고 voice를 바로 놓는다(Started는 나가지 않는다).
        ReleaseDeferredVoice(slot, now);
        if (!keep) {
            ++stats_.voiceLimitRejects;
            EndVoiceless(slot, PlaybackEndReason::VoiceLimit, batch);
        } else {
            NoteSubtitles(slot, batch);
        }

        break;
    case RecordState::Submitted:
        // UE FMixerSource::Stop(au.SourceFadeMin 512 frame)으로 빼앗는다.
        ++stats_.voiceSteals;
        if (keep) {
            DetachVoice(slot, batch, now);
        } else {
            RequestStop(record, audio::DefaultStopFadeFrames, PlaybackEndReason::VoiceLimit);
        }

        break;
    case RecordState::Virtual:
    case RecordState::Inactive:
    case RecordState::BeatPending:
        break;
    }
}

AudioDeviceContext::StartOutcome AudioDeviceContext::StartVoice(uint32 slot, uint64 now) noexcept {
    Record& record = records_[slot];
    const SoundPlayable& playable = *record.sound.Get();
    // 시작 위치: SeekRestart면 논리 커서(되찾을 때 fade-in), 그 밖은 요청한 시작 위치(UE
    // RequestedStartTime — 3.41.1절).
    uint32 start = record.startFrame;
    bool fadeIn = false;
    if (playable.virtualizationMode == SoundVirtualizationMode::SeekRestart) {
        uint32 cursor = static_cast<uint32>(math::Max(record.cursor, 0.0));
        uint32 loopBegin = 0;
        uint32 loopEnd = playable.FrameCount();
        if (playable.looping) {
            EffectiveLoop(playable, loopBegin, loopEnd);
        }

        cursor = cursor < loopEnd ? cursor : loopEnd - 1;
        if (record.everStarted || cursor != record.startFrame) {
            start = cursor;
            fadeIn = true;
        }
    }

    // plugin voice·Soundfield는 voice를 받을 때 정한다(라우팅의 external 기본 버스 제외가 쓴다 —
    // 3.55.5절).
    DecideSpatialization(record);
    // 라우팅을 먼저 만든다(새 버스는 plan을 게시한 뒤에만 쓴다 — 3.45.8절).
    audio::AudioVoiceRoute route;
    uint32 routeEntries[audio::MaxVoiceSends] = {};
    bool routePending = false;
    if (BuildRoute(record, route, routeEntries, routePending, true) != RouteOutcome::Ready) {
        return StartOutcome::BusPending;
    }

    auto voice = mixer_.AcquireVoice();
    if (!voice) {
        return StartOutcome::NoRoom;
    }

    bool slotRejected = false;
    auto clip = AcquireClip(playable, record, start, record.startNow, slotRejected);
    if (!clip) {
        // Reserved voice는 바로 놓을 수 있다.
        (void)mixer_.ReleaseVoice(voice.Value());
        if (!slotRejected) {
            return StartOutcome::Failed;
        }

        return playable.ChannelCount() > audio::NarrowStreamChannels
                   ? StartOutcome::NoWideStreamSlot
                   : StartOutcome::NoStreamSlot;
    }

    record.voice = voice.Value();
    record.clip = clip.Value();
    // SoundGraph 인스턴스에 StartTime과 그동안 낸 파라미터를 적용한다(첫 블록 전 — 3.57.6절).
    ApplyGraphStart(record);
    // 복귀 fade-in은 시작 frame을 본 뒤에 시작한다(시작 대기·Deferred 동안 gain 0 — 3.41.1절).
    record.resume.Set(fadeIn ? 0.0f : 1.0f);
    record.resumePending = fadeIn;

    // 신호 버스 원본 clip은 남은 길이로 열었으니 늘 0부터다(3.54.3절).
    // plugin voice의 설정은 voice를 놓을 때까지 voice 칸이 쥔다(분리 voice가 재생보다 오래 산다).
    audio::AudioVoiceSpatialization spatialization;
    if (record.pluginVoice) {
        spatialization.enabled = true;
        spatialization.settings = AttenuationOf(record)->pluginSettings.Get();
        spatialization.initial = SpatialParamsFor(record);
    }

    // 효과는 voice마다 새로 만든다. 가상화에서 돌아온 소리에 옛 메아리가 겹치지 않는다(3.72.3절).
    const audio::AudioVoiceEffects effects = AcquireVoiceEffects(record);
    record.playsTail = effects.count != 0 && effects.playTails;
    record.tailCut = false;
    record.sourceEnded = false;
    auto play = mixer_.PreparePlay(record.voice, clips_[record.clip].id,
                                   playable.signalSource || playable.generator ? 0u : start,
                                   playable.looping && !playable.generator, ParamsFor(record, now),
                                   route, spatialization, effects);
    if (!play) {
        (void)mixer_.ReleaseVoice(record.voice);
        ReleaseVoiceEffects(record.voice.index);
        record.playsTail = false;
        ReleaseClipUser(record.clip);
        record.voice = audio::AudioVoiceHandle{};
        record.clip = 0;
        record.graphInstance = nullptr;
        record.resume.Set(1.0f);
        record.resumePending = false;
        return StartOutcome::Failed;
    }

    voiceSpatializerSettings_[record.voice.index] =
        record.pluginVoice ? AttenuationOf(record)->pluginSettings : SpatializerSettingsRef{};
    // 새 voice는 참조가 없으므로 라우팅의 버스 수(≤ MaxVoiceSends)는 늘 들어간다.
    const bool retained = AddVoiceBusRefs(record.voice.index, route, routeEntries);
    ROCKS_ASSERT(retained);
    (void)retained;
    record.route = route;
    record.routeDirty = routePending;
    // 박자 재생의 첫 시작은 확정한 기한 frame이다(믹서가 그 frame에 블록 안 offset으로 시작 —
    // 3.52.2절).
    if (record.beatStartFrame != NoBeatStartFrame) {
        play.Value().mixFrame = record.beatStartFrame;
        record.beatStartFrame = NoBeatStartFrame;
    }

    record.play = play.Value();
    record.state = RecordState::Deferred;
    record.started = false;
    record.voiceStartFrame = start;
    // 시작 frame이 올 때까지 커서는 시작 위치에 멈춘다(CollectStarted가 다시 맞춘다).
    record.cursor = static_cast<double>(start);
    record.cursorMixFrame = now;
    record.cursorRunning = false;
    record.cursorUnread = 0;
    record.voicePaused = false;
    record.pendingStopFade = NoPendingStop;
    // 공간 재생과 ramp 중 재생은 묶음마다 다시 게시한다(PublishParams).
    record.paramsDirty = record.spatialized || record.soundfield ||
                         record.volume.IsRamping(RecordNow(record, now)) ||
                         record.pitch.IsRamping(RecordNow(record, now)) ||
                         record.fader.IsRamping(RecordNow(record, now));
    voiceOwners_[record.voice.index] = slot + 1;
    // 앞에 미룬 Play가 있으면 순서를 지키려고 뒤에 붙인다.
    if (!deferred_.IsEmpty() || !TrySubmitPlay(slot)) {
        ROCKS_ASSERT(deferred_.Size() < deferred_.Capacity());
        (void)deferred_.TryPushBack(slot);
        ++stats_.deferredPlays;
    }

    return StartOutcome::Started;
}

void AudioDeviceContext::OnStartFailure(uint32 slot, StartOutcome outcome,
                                        ControlBatch& batch) noexcept {
    Record& record = records_[slot];
    if (outcome == StartOutcome::Failed) {
        ++stats_.failedPlays;
        EndVoiceless(slot, PlaybackEndReason::Failed, batch);
        return;
    }

    // 버스 plan 대기는 자리 부족이 아니다: voice 없이 두고 다음 묶음에 다시 시작한다.
    if (outcome == StartOutcome::BusPending) {
        return;
    }

    // 여유 부족(UE StopOldestStoppingSource): 정지 fade 중 voice 하나를 짧게 끊어 다음 묶음에
    // 자리를 만든다.
    const StreamPool pool = outcome == StartOutcome::NoStreamSlot       ? StreamPool::Narrow
                            : outcome == StartOutcome::NoWideStreamSlot ? StreamPool::Wide
                                                                        : StreamPool::Any;
    if (CutStoppingVoice(pool)) {
        ++stats_.headroomCuts;
    }

    if (KeepsWithoutVoice(*record.sound.Get(), record.remainActive)) {
        ++stats_.resumeFailures;
        NoteSubtitles(slot, batch);
        return;
    }

    if (outcome == StartOutcome::NoStreamSlot || outcome == StartOutcome::NoWideStreamSlot) {
        // 스트림 슬롯이 없다(3.40.3절 — Ignored는 장치 없음이라 따로 둔다). 넓은 풀은 따로도 센다
        // (3.50.7절).
        ++stats_.streamSlotRejects;
        if (outcome == StartOutcome::NoWideStreamSlot) {
            ++stats_.wideStreamSlotRejects;
        }
    } else {
        ++stats_.voiceLimitRejects;
    }

    EndVoiceless(slot, PlaybackEndReason::VoiceLimit, batch);
}

void AudioDeviceContext::DetachVoice(uint32 slot, ControlBatch& batch, uint64 now,
                                     uint32 stealFadeFrames) noexcept {
    Record& record = records_[slot];
    ROCKS_ASSERT(record.state == RecordState::Submitted);
    // Thread 렌더에서는 수거 뒤에 시작이 게시될 수 있다: 떼어 낸 voice는 이벤트를 내지 않으므로
    // 이미 시작했으면 여기서 Started를 낸다(소리가 난 재생은 Started가 있어야 한다).
    bool voiceStarted = record.started;
    if (!record.started) {
        auto status = mixer_.QueryVoice(record.voice);
        if (status && status.Value().startMixFrame != audio::UnsetMixFrame) {
            voiceStarted = true;
            if (!record.everStarted) {
                record.everStarted = true;
                record.beatCommitted = false;
                Emit(batch, PlaybackHandle{slot, record.generation}, PlaybackEventKind::Started,
                     PlaybackEndReason::None, status.Value().startMixFrame);
            }

            record.cursor = static_cast<double>(record.voiceStartFrame);
            record.cursorMixFrame = status.Value().startMixFrame;
            record.cursorUnread = 0;
            record.cursorRunning = true;
        }
    }

    // 시작한 voice가 읽은 만큼 커서를 지금까지 진행한다(뒤는 record 시계 — 3.44.6절).
    if (voiceStarted && record.cursorRunning) {
        AdvanceCursor(record, now, true);
    }

    ROCKS_ASSERT(detached_.Size() < detached_.Capacity());
    DetachedVoice detached;
    detached.voice = record.voice;
    detached.clip = record.clip;
    detached.weight = record.weight;
    detached.sequence = record.sequence;
    detached.scene = record.scene;
    detached.sceneEpoch = record.sceneEpoch;
    detached.uiSound = record.isUiSound;
    detached.params = ParamsFor(record, now);
    // 시작하지 않은 voice는 fade 없이 바로 멈춘다: 늦게 시작해 steal fade 동안 소리를 내면 Started
    // 없는 소리가 된다(3.41.2절).
    if (stealFadeFrames != 0 && voiceStarted) {
        // 동시 발음 steal fade를 떼어 낸 voice가 마저 한다(재생은 가상이 된다 — 3.41.2절).
        detached.fading = true;
        detached.fader.Set(1.0f, StealFadeFloorDb);
        detached.fader.StartTo(0.0f, now, stealFadeFrames);
        detached.fadeEnd = now + stealFadeFrames;
    } else {
        (void)mixer_.RequestStop(record.voice, audio::DefaultStopFadeFrames,
                                 audio::AudioStopTail::Cut);
    }

    (void)detached_.TryPushBack(detached);
    voiceOwners_[record.voice.index] = 0;
    RemoveSlot(awaitingStart_, slot);
    record.voice = audio::AudioVoiceHandle{};
    record.clip = 0;
    record.graphInstance = nullptr;
    record.started = false;
    record.paramsDirty = false;
    record.resume.Set(1.0f);
    record.resumePending = false;
    record.state = RecordState::Voiceless;
    record.voicePaused = false;
    record.playsTail = false;
    // 시작하기 전에 떼었으면 그 voice의 시작 위치에서 커서를 돌린다. 시작했으면 위에서 지금까지
    // 진행했다. 이 뒤는 record 시계다.
    if (!record.cursorRunning) {
        record.cursor = static_cast<double>(record.voiceStartFrame);
        record.cursorRunning = true;
    }

    record.cursorMixFrame = RecordNow(record, now);
}

void AudioDeviceContext::ReleaseDeferredVoice(uint32 slot, uint64 now) noexcept {
    Record& record = records_[slot];
    ROCKS_ASSERT(record.state == RecordState::Deferred);
    // Play 명령을 보내지 않았으므로 준비를 버리고(Reserved로) 바로 놓는다.
    const bool abandoned = mixer_.AbandonPreparedPlay(record.voice).IsOk();
    const bool released = abandoned && mixer_.ReleaseVoice(record.voice).IsOk();
    ROCKS_ASSERT(released);
    (void)released;
    ReleaseVoiceBusRefs(record.voice.index);
    voiceSpatializerSettings_[record.voice.index] = SpatializerSettingsRef{};
    ReleaseVoiceEffects(record.voice.index);
    record.playsTail = false;
    ReleaseClipUser(record.clip);
    voiceOwners_[record.voice.index] = 0;
    RemoveSlot(deferred_, slot);
    record.voice = audio::AudioVoiceHandle{};
    record.clip = 0;
    record.graphInstance = nullptr;
    record.started = false;
    record.paramsDirty = false;
    record.pendingStopFade = NoPendingStop;
    record.resume.Set(1.0f);
    record.resumePending = false;
    record.state = RecordState::Voiceless;
    record.voicePaused = false;
    record.cursor = static_cast<double>(record.voiceStartFrame);
    record.cursorRunning = true;
    record.cursorMixFrame = RecordNow(record, now);
}

bool AudioDeviceContext::CutStoppingVoice(StreamPool streamPool) noexcept {
    // 원본이 끝나고 꼬리만 나는 재생을 먼저 끊는다. 그 다음은 정지 fade 중 voice 가운데 W가 가장
    // 낮은 것, 동률이면 먼저 수락한 재생의 것이다(UE StopOldestStoppingSource — AD 4377–4446, 동률
    // 규칙은 Rocks — 7절). 스트림 슬롯이 모자라면 같은 풀의 스트림 슬롯을 쥔 voice만 본다(다른
    // voice·다른 풀을 끊어도 그 슬롯이 생기지 않는다 — 3.50.7절). fade가 이미 짧으면 끊지 않는다.
    constexpr usize None = NumericLimits<usize>::Max();
    const auto eligible = [&](uint32 clip, uint32 stopFade) noexcept {
        if (stopFade <= MinStopFadeFrames) {
            return false;
        }

        if (streamPool == StreamPool::Any) {
            return true;
        }

        const ClipEntry& entry = clips_[clip];
        return entry.hasStreamSlot && streams_ != nullptr &&
               streams_->IsWideSlot(entry.streamSlot) == (streamPool == StreamPool::Wide);
    };
    usize bestDetached = None;
    usize bestRecord = None;
    float bestWeight = 0.0f;
    uint64 bestSequence = 0;
    bool bestTail = false;
    const auto better = [&](bool tail, float weight, uint64 sequence) noexcept {
        if ((bestDetached == None && bestRecord == None) || tail != bestTail) {
            return tail || !bestTail;
        }

        return weight < bestWeight || (weight == bestWeight && sequence < bestSequence);
    };

    for (usize index = 0; index < detached_.Size(); ++index) {
        const DetachedVoice& voice = detached_[index];
        if (eligible(voice.clip, voice.stopFade) && better(false, voice.weight, voice.sequence)) {
            bestDetached = index;
            bestRecord = None;
            bestWeight = voice.weight;
            bestSequence = voice.sequence;
        }
    }

    for (usize index = 0; index < records_.Size(); ++index) {
        const Record& record = records_[index];
        // 꼬리를 남기는 정지는 fade가 짧아도 오래 간다.
        const uint32 fade = record.playsTail && !record.tailCut ? NoPendingStop : record.stopFade;
        if (record.state == RecordState::Submitted &&
            (record.stopRequested || record.sourceEnded) && eligible(record.clip, fade) &&
            better(record.sourceEnded, record.weight, record.sequence)) {
            bestTail = record.sourceEnded;
            bestRecord = index;
            bestDetached = None;
            bestWeight = record.weight;
            bestSequence = record.sequence;
        }
    }

    if (bestDetached != None) {
        detached_[bestDetached].stopFade = MinStopFadeFrames;
        detached_[bestDetached].fading = false;
        (void)mixer_.RequestStop(detached_[bestDetached].voice, MinStopFadeFrames,
                                 audio::AudioStopTail::Cut);
        return true;
    }

    if (bestRecord != None) {
        CutTail(records_[bestRecord]);
        return true;
    }

    return false;
}

void AudioDeviceContext::EndVoiceless(uint32 slot, PlaybackEndReason reason,
                                      ControlBatch& batch) noexcept {
    Record& record = records_[slot];
    ROCKS_ASSERT(record.state == RecordState::Voiceless || record.state == RecordState::Virtual);
    LeaveConcurrencyGroups(slot, mixer_.CompletedMixFrame());
    // 한 번도 소리를 내지 않았으면 끝 frame이 없다(3.41.4절).
    const uint64 mixFrame = record.everStarted ? mixer_.CompletedMixFrame() : audio::UnsetMixFrame;
    // 기한 전에 끝난 박자 재생은 박자 명령을 Canceled로 끝낸다.
    if (record.beatCommitted) {
        beats_.CancelPlay(slot, batch.beatEvents);
    }

    Emit(batch, PlaybackHandle{slot, record.generation}, PlaybackEventKind::Ended, reason,
         mixFrame);
    ReleaseRecordModulation(record);
    ReleaseRecordSignalSends(record);
    record = Record{};
}

} // namespace rocks
