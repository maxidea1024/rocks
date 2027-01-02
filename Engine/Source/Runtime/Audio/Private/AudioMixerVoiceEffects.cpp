#include "AudioMixerInternal.h"

#include <Audio/AudioMixer.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>

// voice마다 거는 효과다(Docs/Design/AudioSystem 3.72.2절, UE
// FMixerSourceManager::ComputePostSourceEffectBuffer). 제어 쪽(효과 칸·묶음·bypass 게시)과 RT
// 쪽(체인 실행·정지·꼬리)이 함께 있다.
namespace rocks::audio {

using mixer_internal::HighWordShift;
using mixer_internal::WithChannels;

namespace {

// bypass word의 게시됨 bit다(mask 0과 게시한 적 없음을 가른다).
constexpr uint32 BypassPublishedBit = 0x80000000u;
// bypass를 바꿀 때 효과 앞뒤 소리를 섞어 옮기는 길이(frame)다.
constexpr uint32 BypassFadeFrames = 512;
// 꼬리가 끝났다고 보기까지 조용해야 하는 가장 짧은 시간은 1초를 이 값으로 나눈 것이다(100 ms).
constexpr uint32 TailHoldDivisor = 10;

bool IsBypassed(uint32 mask, uint32 effect) noexcept {
    return ((mask >> effect) & 1u) != 0;
}

} // namespace

// --- 제어 쪽 ---

Result<AudioEffectHandle> AudioMixer::AcquireVoiceEffect(UniquePtr<AudioEffect> effect) noexcept {
    // convolution은 늘 블록 전체를 받아야 해서 아직 voice에 걸 수 없다(3.72.4절 AU17d).
    if (!effect || effect->Channels() == 0 || effect->Channels() > MaxVoiceEffectChannels ||
        effect->MaxFrames() < config_.blockFrames ||
        effect->Kind() == AudioEffectKind::Convolution ||
        (effect->InputChannelOverride() != 0 &&
         effect->InputChannelOverride() != effect->Channels())) {
        return Result<AudioEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = config_.maxEffects; index < controlEffects_.Size(); ++index) {
        ControlEffect& slot = controlEffects_[index];
        if (!slot.acquired) {
            slot.acquired = true;
            slot.bound = false;
            slot.played = false;
            slot.kind = effect->Kind();
            slot.effect = Move(effect);
            return Result<AudioEffectHandle>::Success(AudioEffectHandle{index, slot.generation});
        }
    }

    return Result<AudioEffectHandle>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> AudioMixer::ValidateVoiceEffects(const AudioVoiceEffects& effects,
                                              uint32 channels) const noexcept {
    if (effects.count > MaxVoiceEffects) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < effects.count; ++index) {
        const AudioEffectHandle handle = effects.effects[index];
        if (handle.index >= controlEffects_.Size() || !controlEffects_[handle.index].acquired ||
            controlEffects_[handle.index].generation != handle.generation) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        const ControlEffect& slot = controlEffects_[handle.index];
        if (handle.index < config_.maxEffects || slot.bound ||
            slot.effect->Channels() != channels) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (effects.effects[earlier].index == handle.index) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

void AudioMixer::BindVoiceEffects(AudioVoiceHandle voice,
                                  const AudioVoiceEffects& effects) noexcept {
    ControlVoice& control = controlVoices_[voice.index];
    StartVoiceEffects& start = sharedVoices_[voice.index].startEffects;
    control.effectCount = effects.count;
    control.playsTail = effects.count != 0 && effects.playTails;
    // 버린 Play(AbandonPreparedPlay)에 낸 bypass를 잇지 않는다. RT는 아직 이 수명을 읽지 않는다.
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&sharedVoices_[voice.index].effectBypass,
                                                          uint64{0});
    start.count = effects.count;
    start.bypassMask = effects.bypassMask;
    start.playTails = effects.playTails;
    for (uint32 index = 0; index < effects.count; ++index) {
        const AudioEffectHandle handle = effects.effects[index];
        control.effects[index] = handle;
        ControlEffect& effect = controlEffects_[handle.index];
        if (effect.played) {
            effect.effect->Reset();
        }

        effect.bound = true;
        effect.played = true;
        start.slots[index] = handle.index;
        start.generations[index] = handle.generation;
        start.effects[index] = effect.effect.Get();
    }
}

void AudioMixer::UnbindVoiceEffects(ControlVoice& slot) noexcept {
    for (uint32 index = 0; index < slot.effectCount; ++index) {
        controlEffects_[slot.effects[index].index].bound = false;
    }

    slot.effectCount = 0;
}

Result<void> AudioMixer::PublishVoiceEffectBypass(AudioVoiceHandle voice, uint32 mask) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return checked;
    }

    const uint64 word =
        (static_cast<uint64>(voice.generation) << HighWordShift) | BypassPublishedBit | mask;
    platform::AtomicStore<platform::MemoryOrder::Release>(&sharedVoices_[voice.index].effectBypass,
                                                          word);
    return Result<void>::Success();
}

// --- RT 쪽 ---

void AudioMixer::StartVoiceEffectState(uint32 index, VoiceSlot& slot) noexcept {
    VoiceEffectState& state = slot.effects;
    state.bound = sharedVoices_[index].startEffects;
    state.cutStop = false;
    state.sourceEnded = false;
    state.tailFrames = 0;
    state.silentFrames = 0;
    state.lastBypass = 0;
    state.tailFade.Reset(1.0f);
    for (uint32 effect = 0; effect < state.bound.count; ++effect) {
        const bool bypassed = IsBypassed(state.bound.bypassMask, effect);
        state.mix[effect].Reset(bypassed ? 0.0f : 1.0f);
        state.running[effect] = !bypassed;
        // 묶기 전에 게시한 값도 첫 조각부터 쓴다.
        ApplyEffectSeqlock(state.bound.slots[effect], state.bound.generations[effect],
                           *state.bound.effects[effect]);
    }

    if (state.bound.count != 0) {
        ApplyVoiceEffectBypass(index, slot, true);
    }
}

void AudioMixer::ApplyVoiceEffectBypass(uint32 index, VoiceSlot& slot, bool immediate) noexcept {
    VoiceEffectState& state = slot.effects;
    const uint64 word =
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&sharedVoices_[index].effectBypass);
    if (word == state.lastBypass || static_cast<uint32>(word >> HighWordShift) != slot.generation) {
        return;
    }

    state.lastBypass = word;
    const uint32 mask = static_cast<uint32>(word & mixer_internal::LowWordMask);
    for (uint32 effect = 0; effect < state.bound.count; ++effect) {
        const float target = IsBypassed(mask, effect) ? 0.0f : 1.0f;
        if (target != state.mix[effect].Target()) {
            state.mix[effect].SetTarget(target, immediate ? 0 : BypassFadeFrames);
        }

        // 한 번 켜진 효과는 꺼도 계속 진행한다. 다시 켤 때 옛 소리가 나지 않는다.
        state.running[effect] = state.running[effect] || target != 0.0f;
    }
}

void AudioMixer::ProcessVoiceEffectSeqlocks() noexcept {
    for (uint32 index = 0; index < voices_.Size(); ++index) {
        VoiceSlot& slot = voices_[index];
        if (slot.effects.bound.count == 0 ||
            (slot.state != AudioVoiceState::Playing && slot.state != AudioVoiceState::Stopping)) {
            continue;
        }

        // 아직 소리를 내지 않은 voice는 섞어 옮길 것이 없다.
        ApplyVoiceEffectBypass(index, slot, slot.startDeferred || slot.awaitingStream);
        const StartVoiceEffects& bound = slot.effects.bound;
        for (uint32 effect = 0; effect < bound.count; ++effect) {
            ApplyEffectSeqlock(bound.slots[effect], bound.generations[effect],
                               *bound.effects[effect]);
        }
    }
}

bool AudioMixer::KeepsTail(const VoiceEffectState& state, AudioStopTail tail) noexcept {
    // 꼬리를 내지 않는 voice, 이미 꼬리만 나는 voice, 꼬리까지 끝내는 중인 voice는 효과 뒤에서
    // 줄인다.
    return tail == AudioStopTail::Play && state.bound.playTails && !state.sourceEnded &&
           !state.cutStop;
}

bool AudioMixer::StopVoiceEffects(VoiceSlot& slot, uint32 fadeFrames, AudioStopTail tail,
                                  AudioVoiceEndReason reason) noexcept {
    VoiceEffectState& state = slot.effects;
    const bool keepsTail = KeepsTail(state, tail);
    GainRamp& fade = keepsTail ? slot.fade : state.tailFade;
    // 앞서 줄이던 것보다 늦게 끝내지 않는다.
    const bool earlier = fade.Target() != 0.0f || fadeFrames < fade.RemainingFrames();
    if (!earlier && (keepsTail || state.cutStop)) {
        return false;
    }

    slot.state = AudioVoiceState::Stopping;
    slot.stopReason = reason;
    state.cutStop = !keepsTail;
    if (earlier) {
        fade.SetTarget(0.0f, fadeFrames);
    }

    return true;
}

void AudioMixer::EndVoiceSource(uint32 index, VoiceSlot& slot,
                                AudioVoiceEndReason reason) noexcept {
    VoiceEffectState& state = slot.effects;
    state.sourceEnded = true;
    state.endReason = reason;
    platform::AtomicStore<platform::MemoryOrder::Release>(
        &sharedVoices_[index].sourceEndedGeneration, slot.generation);
    // 꼬리를 내지 않아도 효과에 남은 소리를 짧게 줄여 끝낸다(바로 자르면 딱 소리가 난다).
    if (!state.bound.playTails && state.tailFade.Target() != 0.0f) {
        state.tailFade.SetTarget(0.0f, DefaultStopFadeFrames);
    }
}

void AudioMixer::RunVoiceEffects(VoiceSlot& slot, const PlanarView& voice) noexcept {
    VoiceEffectState& state = slot.effects;
    const uint32 frames = voice.frameCount;
    for (uint32 index = 0; index < state.bound.count; ++index) {
        if (!state.running[index]) {
            continue;
        }

        AudioEffect& effect = *state.bound.effects[index];
        const PlanarView output =
            WithChannels(voiceEffectScratch_.View(frames), voice.channelCount);
        effect.Process(voice, nullptr, output);
        ++counters_.effectsProcessed;
        const float dry = effect.DryLevel();
        const bool mixing = state.mix[index].IsRamping();
        if (!mixing && state.mix[index].Current() == 0.0f) {
            continue;
        }

        for (uint32 channel = 0; channel < voice.channelCount; ++channel) {
            // 채널마다 같은 ramp를 쓴다.
            float* samples = voice.channels[channel];
            const float* processed = output.channels[channel];
            if (!mixing) {
                for (uint32 frame = 0; frame < frames; ++frame) {
                    samples[frame] = processed[frame] + samples[frame] * dry;
                }

                continue;
            }

            GainRamp mix = state.mix[index];
            for (uint32 frame = 0; frame < frames; ++frame) {
                const float input = samples[frame];
                const float wet = processed[frame] + input * dry;
                samples[frame] = input + (wet - input) * mix.Current();
                mix.Advance(1);
            }
        }

        state.mix[index].Advance(frames);
    }

    // 꼬리의 끝은 체인 출력으로 본다(뒤의 이득이 0이어도 소리가 남아 있으면 끝난 것이 아니다).
    if (state.sourceEnded) {
        uint32 trailing = frames;
        for (uint32 channel = 0; channel < voice.channelCount; ++channel) {
            uint32 quiet = 0;
            while (quiet < trailing &&
                   math::Abs(voice.channels[channel][frames - 1 - quiet]) < VoiceTailSilence) {
                ++quiet;
            }

            trailing = quiet;
        }

        state.silentFrames = trailing == frames ? state.silentFrames + frames : trailing;
    }

    state.outputGain.Apply(voice);
    state.tailFade.Apply(voice);
}

uint64 AudioMixer::VoiceTailHoldFrames(const VoiceSlot& slot) const noexcept {
    // 효과가 낼 수 있는 가장 긴 틈보다 오래 조용해야 끝이다(delay의 메아리 사이).
    uint64 hold = 0;
    for (uint32 index = 0; index < slot.effects.bound.count; ++index) {
        if (slot.effects.running[index]) {
            hold += slot.effects.bound.effects[index]->TailHoldFrames();
        }
    }

    const uint64 minimum = config_.sampleRate / TailHoldDivisor;
    return hold > minimum ? hold : minimum;
}

} // namespace rocks::audio
