#include "AudioDeviceContext.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Core/Diagnostics/Log.h>

// 장치 리버브다(Docs/Design/AudioSystem 3.48.3절 AU7h1, UE 마스터 리버브 submix·
// FAudioEffectsManager::SetReverbSettings·FAudioReverbEffect::Interpolate). 엔진 버스
// ReverbReturn에 plate 리버브 하나를 두고, 게임이 고른 목표로 mix clock 진행률 보간한 값을 묶음마다
// 게시한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioReverb{"AudioReverb"};

float LerpBypass(bool startBypass, float start, bool endBypass, float end, float t) noexcept {
    // UE InterpolateWithBypass: bypass 쪽 값은 0이다.
    const float from = startBypass ? 0.0f : start;
    const float to = endBypass ? 0.0f : end;
    return from * (1.0f - t) + to * t;
}

} // namespace

audio::ReverbEffectParams
AudioDeviceContext::InterpolateReverb(const audio::ReverbEffectParams& start,
                                      const audio::ReverbEffectParams& end, float t) noexcept {
    if (t >= 1.0f) {
        return end;
    }

    if (t <= 0.0f) {
        return start;
    }

    audio::ReverbEffectParams value = end;
    value.wetLevel = start.wetLevel * (1.0f - t) + end.wetLevel * t;
    const bool startEarly = start.bypassEarlyReflections;
    const bool endEarly = end.bypassEarlyReflections;
    value.gainHf = LerpBypass(startEarly, start.gainHf, endEarly, end.gainHf, t);
    value.reflectionsGain =
        LerpBypass(startEarly, start.reflectionsGain, endEarly, end.reflectionsGain, t);
    value.reflectionsDelay =
        LerpBypass(startEarly, start.reflectionsDelay, endEarly, end.reflectionsDelay, t);
    const bool startLate = start.bypassLateReflections;
    const bool endLate = end.bypassLateReflections;
    value.density = LerpBypass(startLate, start.density, endLate, end.density, t);
    value.diffusion = LerpBypass(startLate, start.diffusion, endLate, end.diffusion, t);
    value.gain = LerpBypass(startLate, start.gain, endLate, end.gain, t);
    value.decayTime = LerpBypass(startLate, start.decayTime, endLate, end.decayTime, t);
    value.decayHfRatio = LerpBypass(startLate, start.decayHfRatio, endLate, end.decayHfRatio, t);
    value.lateGain = LerpBypass(startLate, start.lateGain, endLate, end.lateGain, t);
    value.lateDelay = LerpBypass(startLate, start.lateDelay, endLate, end.lateDelay, t);
    value.airAbsorptionGainHf =
        LerpBypass(startLate, start.airAbsorptionGainHf, endLate, end.airAbsorptionGainHf, t);
    // 양쪽 다 bypass일 때만 bypass다.
    value.bypassEarlyReflections = startEarly && endEarly;
    value.bypassLateReflections = startLate && endLate;
    return value;
}

audio::ReverbEffectParams
AudioDeviceContext::ClampReverb(audio::ReverbEffectParams value) noexcept {
    // 효과 값 검사 범위로 자른다(UE는 변환 안의 DecayCurve·clamp가 흡수 — 3.48.3절).
    value.reflectionsDelay =
        math::Clamp(value.reflectionsDelay, 0.0f, audio::MaxReverbReflectionsDelay);
    value.gainHf = math::Clamp(value.gainHf, 0.0f, 1.0f);
    value.reflectionsGain =
        math::Clamp(value.reflectionsGain, 0.0f, audio::MaxReverbReflectionsGain);
    value.lateDelay = math::Clamp(value.lateDelay, 0.0f, audio::MaxReverbLateDelay);
    value.decayTime =
        math::Clamp(value.decayTime, audio::MinReverbDecayTime, audio::MaxReverbDecayTime);
    value.density = math::Clamp(value.density, 0.0f, 1.0f);
    value.diffusion = math::Clamp(value.diffusion, 0.0f, 1.0f);
    value.airAbsorptionGainHf = math::Clamp(value.airAbsorptionGainHf, 0.0f, 1.0f);
    value.decayHfRatio =
        math::Clamp(value.decayHfRatio, audio::MinReverbDecayHfRatio, audio::MaxReverbDecayHfRatio);
    value.lateGain = math::Clamp(value.lateGain, 0.0f, audio::MaxReverbLateGain);
    value.gain = math::Clamp(value.gain, 0.0f, 1.0f);
    value.wetLevel = math::Clamp(value.wetLevel, 0.0f, 1.0f);
    value.dryLevel = 0.0f;
    value.bypass = false;
    return value;
}

bool AudioDeviceContext::SameReverb(const audio::ReverbEffectParams& a,
                                    const audio::ReverbEffectParams& b) noexcept {
    return a.bypassEarlyReflections == b.bypassEarlyReflections &&
           a.reflectionsDelay == b.reflectionsDelay && a.gainHf == b.gainHf &&
           a.reflectionsGain == b.reflectionsGain &&
           a.bypassLateReflections == b.bypassLateReflections && a.lateDelay == b.lateDelay &&
           a.decayTime == b.decayTime && a.density == b.density && a.diffusion == b.diffusion &&
           a.airAbsorptionGainHf == b.airAbsorptionGainHf && a.decayHfRatio == b.decayHfRatio &&
           a.lateGain == b.lateGain && a.gain == b.gain && a.wetLevel == b.wetLevel &&
           a.dryLevel == b.dryLevel && a.bypass == b.bypass && a.quad == b.quad;
}

Result<void> AudioDeviceContext::RegisterReverbReturn() noexcept {
    // 엔진 리버브 버스(UE 마스터 리버브 submix — 부모 Main, background mute 참)다. 효과는 plate
    // 리버브 하나이고 참조 하나를 영구히 쥔다(3.48.3절).
    auto effects = SharedPtr<BusEffectChainValue>::TryMake(allocator_);
    auto chain = SharedPtr<MixBusChain>::TryMake(allocator_);
    if (!effects || !chain) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    BusEffectChainValue& value = *effects.Value().Get();
    value.count = 1;
    value.autoDisable = true;
    value.autoDisableTime = ReverbReturnAutoDisableSeconds;
    value.entries[0].presetKey = ReverbReturnPresetKey;
    value.entries[0].params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Reverb);
    value.entries[0].params.reverb = ClampReverb(reverbCurrent_);
    MixBusChain& bus = *chain.Value().Get();
    bus.links[0].key = ReverbReturnBusKey;
    bus.links[0].muteWhenBackgrounded = true;
    bus.links[0].effects = BusEffectChainRef(effects.Value());
    bus.depth = 1;
    bus.serial = NextMixBusSerial();
    reverbReturnRef_ = MixBusRef(chain.Value());
    bool fallback = false;
    const uint32 entry = RegisterBus(reverbReturnRef_, fallback);
    if (fallback || entry == MasterBusEntry) {
        // 칸은 따로 잡아 두어 모자랄 수 없다(계약 위반).
        Log::Error(LogAudioReverb, "Reverb return bus could not get a mixer bus slot");
        reverbReturnRef_ = MixBusRef{};
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    RetainBus(entry);
    reverbEntry_ = entry;
    return Result<void>::Success();
}

audio::AudioEffectHandle AudioDeviceContext::ReverbEffectHandle() const noexcept {
    if (reverbEntry_ == NoBusEntry) {
        return {};
    }

    const BusEffectState& state = busEntries_[reverbEntry_].effects;
    return state.chainCount != 0 && state.chains[0].count != 0 ? state.chains[0].slots[0].handle
                                                               : audio::AudioEffectHandle{};
}

void AudioDeviceContext::ApplyReverbTarget(const ControlBatch& batch, uint64 now) noexcept {
    reverbMultichannel_ = batch.reverbMultichannel;
    if (!batch.reverbChanged) {
        return;
    }

    // UE SetReverbSettings: apply·프리셋·volume이 바뀔 때만 새 전환이다(fade만 바뀌면 아니다).
    const ReverbSettingsValue& next = batch.reverbTarget;
    const uint64 nextKey = next.preset.HasValue() ? next.preset.Value().presetKey : 0u;
    const uint64 lastKey =
        reverbTarget_.preset.HasValue() ? reverbTarget_.preset.Value().presetKey : 0u;
    const bool restart = !reverbHasTarget_ || next.apply != reverbTarget_.apply ||
                         nextKey != lastKey || next.volume != reverbTarget_.volume;
    reverbTarget_ = next;
    reverbHasTarget_ = true;
    if (!restart) {
        return;
    }

    // 시작값은 지금 게시한 값(진행 중 보간을 이 frame에서 끊는다 — bypass를 잡아 둔 단계 포함)이다.
    reverbStart_ = reverbPublishedValid_ ? reverbPublished_ : reverbCurrent_;
    // UE operator=(UReverbEffect*): 프리셋이 있으면 그 값(apply 거짓이면 volume 0), 없으면 끝값을
    // 바꾸지 않고 volume만 0이다.
    if (next.preset.HasValue()) {
        reverbLastPreset_ = next.preset.Value().params;
        reverbEndKey_ = nextKey;
    }

    reverbEnd_ = reverbLastPreset_;
    reverbEnd_.wetLevel = next.apply && next.preset.HasValue() ? next.volume : 0.0f;

    reverbStartFrame_ = now;
    reverbLengthFrames_ = SecondsToMixFrames(static_cast<double>(next.fadeSeconds));
    reverbDone_ = false;
    reverbEarlyHeld_ = false;
    reverbLateHeld_ = false;
    ++stats_.reverbTransitions;
}

void AudioDeviceContext::UpdateReverb(uint64 now) noexcept {
    const audio::AudioEffectHandle handle = ReverbEffectHandle();
    const bool tailSilent =
        reverbEntry_ != NoBusEntry && mixer_.IsBusTailSilent(busEntries_[reverbEntry_].handle);
    if (!reverbDone_) {
        // mix clock은 단조 증가지만 시작 frame 앞이면 0으로 본다(방어).
        float t = 0.0f;
        if (reverbLengthFrames_ == 0 || now >= reverbStartFrame_ + reverbLengthFrames_) {
            t = 1.0f;
        } else if (now > reverbStartFrame_) {
            t = static_cast<float>(now - reverbStartFrame_) /
                static_cast<float>(reverbLengthFrames_);
        }
        reverbCurrent_ = InterpolateReverb(reverbStart_, reverbEnd_, t);
        if (t >= 1.0f) {
            // bypass 지연(AD27): 끝값이 bypass인 단계는 기한까지 0 값으로 켜 둔다.
            reverbDone_ = true;
            reverbEarlyHeld_ =
                reverbEnd_.bypassEarlyReflections && !reverbStart_.bypassEarlyReflections;
            reverbLateHeld_ =
                reverbEnd_.bypassLateReflections && !reverbStart_.bypassLateReflections;
            reverbEarlyDeadline_ =
                now + SecondsToMixFrames(static_cast<double>(ReverbEarlyBypassHoldSeconds));
            reverbLateDeadline_ =
                now + SecondsToMixFrames(static_cast<double>(ReverbLateBypassHoldSeconds));
        }
    }

    audio::ReverbEffectParams published = reverbCurrent_;
    if (reverbEarlyHeld_ && (now >= reverbEarlyDeadline_ || tailSilent)) {
        reverbEarlyHeld_ = false;
    }

    if (reverbLateHeld_ && (now >= reverbLateDeadline_ || tailSilent)) {
        reverbLateHeld_ = false;
    }

    if (reverbEarlyHeld_) {
        published.bypassEarlyReflections = false;
        published.gainHf = 0.0f;
        published.reflectionsGain = 0.0f;
        published.reflectionsDelay = 0.0f;
    }

    if (reverbLateHeld_) {
        published.bypassLateReflections = false;
        published.density = 0.0f;
        published.diffusion = 0.0f;
        published.gain = 0.0f;
        published.decayTime = 0.0f;
        published.decayHfRatio = 0.0f;
        published.lateGain = 0.0f;
        published.lateDelay = 0.0f;
        published.airAbsorptionGainHf = 0.0f;
    }

    published = ClampReverb(published);
    published.quad = reverbQuad_;
    stats_.reverbWet = published.wetLevel;
    stats_.reverbPresetKey = reverbEndKey_;
    stats_.reverbBypassHolds = (reverbEarlyHeld_ ? 1u : 0u) + (reverbLateHeld_ ? 1u : 0u);
    if (handle.IsValid() && (!reverbPublishedValid_ || !SameReverb(published, reverbPublished_))) {
        audio::AudioEffectParams params =
            audio::MakeAudioEffectParams(audio::AudioEffectKind::Reverb);
        params.reverb = published;
        if (auto sent = mixer_.PublishEffectParams(handle, params); sent) {
            reverbPublished_ = published;
            reverbPublishedValid_ = true;
        } else {
            Log::Error(LogAudioReverb, "Reverb value was rejected ({Error})",
                       ErrorCodeName(sent.Error()));
        }
    }

    // 활성(wet이 지금이나 끝에서 0보다 큼)이 바뀌면 리버브 send를 다시 낸다(3.48.3절 — 비활성이면
    // send를 싣지 않는다, 입력 × wet 0이라 출력은 같다).
    const bool active = reverbEntry_ != NoBusEntry &&
                        (reverbCurrent_.wetLevel > 0.0f || reverbEnd_.wetLevel > 0.0f);
    if (active != reverbActive_) {
        reverbActive_ = active;
        for (Record& record : records_) {
            record.routeDirty = record.routeDirty || record.state == RecordState::Submitted;
        }
    }
}

float AudioDeviceContext::ReverbSendLevelFor(const Record& record,
                                             bool& distanceDependent) const noexcept {
    // 켬 판정(UE SoundWave.cpp 3793·3899): 재생 reverb OR 분류 잎 reverb(분류 없으면 재생 값),
    // 음악이 아니고, 3채널 이상이면 audio.reverb.multichannel.
    distanceDependent = false;
    if (!reverbActive_) {
        return 0.0f;
    }

    const SoundPlayable& playable = *record.sound.Get();
    const SoundCategoryChain* category = record.category.Get();
    const bool hasCategory = category != nullptr && category->depth != 0;
    const bool reverb = record.reverb || (hasCategory && category->links[0].properties.reverb);
    if (!reverb || record.categoryValues.isMusic ||
        (playable.ChannelCount() > MaxReverbStereoChannels && !reverbMultichannel_)) {
        return 0.0f;
    }

    // 감쇠 방법은 위치 재생에만 쓴다(UE PlaySound2D는 bHasAttenuationSettings를 세우지 않아 2D 양
    // — 공간화 판정 record.spatialized와 같다).
    const SoundAttenuation* attenuation = record.spatialized && playable.attenuation.HasValue()
                                              ? &playable.attenuation.Value()
                                              : nullptr;
    // 거리 방법이면 지금 양이 0이어도 묶음마다 다시 본다(리스너가 움직이면 생긴다).
    distanceDependent = attenuation != nullptr && attenuation->enableReverbSend &&
                        attenuation->reverbSendMethod != ReverbSendMethod::Manual;
    const float amount =
        hasCategory ? category->links[0].properties.default2DReverbSendAmount : 0.0f;
    return EvaluateReverbSendLevel(attenuation, amount, record.listenerDistance);
}

} // namespace rocks
