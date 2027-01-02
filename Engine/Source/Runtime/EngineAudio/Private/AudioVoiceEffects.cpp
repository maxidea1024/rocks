#include "AudioDeviceContext.h"
#include "UpdateTable.h"

#include <Audio/AudioEffect.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// 소리마다 거는 효과다(Docs/Design/AudioSystem 3.72.3절, UE FMixerSourceManager의 source effect
// chain). voice를 만들 때 효과를 만들고 믹서가 voice를 놓은 뒤 효과를 놓는다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioVoiceEffects{"AudioVoiceEffects"};

} // namespace

const SoundEffectValue& AudioDeviceContext::SoundEffectValueFor(const SoundEffectValue& value,
                                                                uint64 serial) const noexcept {
    for (const SoundEffectPresetUpdate& update : soundEffectPresets_) {
        if (update.value.presetKey == value.presetKey && update.serial > serial) {
            return update.value;
        }
    }

    return value;
}

audio::AudioVoiceEffects AudioDeviceContext::AcquireVoiceEffects(const Record& record) noexcept {
    audio::AudioVoiceEffects bound;
    // 재생을 낸 뒤(또는 사운드를 로드한 뒤) 바뀐 체인이 있으면 그것을 쓴다.
    const SoundEffectChainValue* chain = record.soundEffects.Get();
    uint64 serial = record.soundEffectSerial;
    if (chain != nullptr && chain->chainKey != 0) {
        for (const SoundEffectChainUpdate& update : soundEffectChains_) {
            if (update.chain.Get()->chainKey == chain->chainKey && update.serial > serial) {
                chain = update.chain.Get();
                serial = update.valueSerial;
                break;
            }
        }
    }

    if (chain == nullptr || chain->count == 0) {
        return bound;
    }

    const SoundPlayable& playable = *record.sound.Get();
    const uint32 channels = playable.ChannelCount();
    if (channels > audio::MaxVoiceEffectChannels) {
        // UE SupportsChannelCount도 체인을 걸지 않는다.
        if (WarnSoundOnce(playable, SoundWarning::EffectChannels)) {
            Log::Warning(LogAudioVoiceEffects,
                         "Sound {Asset} has {Channels} channels; effect chains support up to "
                         "{Limit}, so it plays without effects",
                         playable.asset, channels, audio::MaxVoiceEffectChannels);
        }

        return bound;
    }

    const audio::AudioMixerConfig& config = mixer_.Config();
    VoiceEffectChain& held = voiceEffects_[record.voice.index];
    held.chainKey = chain->chainKey;
    for (uint32 index = 0; index < chain->count; ++index) {
        const SoundEffectValue& value = SoundEffectValueFor(chain->entries[index], serial);
        ErrorCode error = ErrorCode::None;
        auto made = audio::CreateAudioEffect(value.params, config.sampleRate, channels,
                                             config.blockFrames, allocator_);
        if (made) {
            auto acquired = mixer_.AcquireVoiceEffect(Move(made.Value()));
            if (acquired) {
                held.effects[held.count] = acquired.Value();
                held.presetKeys[held.count] = value.presetKey;
                ++held.count;
                ++stats_.liveVoiceEffects;
                continue;
            }

            error = acquired.Error();
        } else {
            error = made.Error();
        }

        // 체인의 일부만 걸면 다른 소리가 된다. 모두 놓고 효과 없이 낸다.
        ReleaseVoiceEffects(record.voice.index);
        ++stats_.voiceEffectFailures;
        if (!voiceEffectFailureWarned_) {
            voiceEffectFailureWarned_ = true;
            Log::Warning(LogAudioVoiceEffects,
                         "Effect chain of sound {Asset} could not be created ({Error}); it plays "
                         "without effects (effect slots: {Limit}, audio.mixer.maxvoiceeffects)",
                         playable.asset, ErrorCodeName(error), config.maxVoiceEffects);
        }

        return bound;
    }

    bound.count = held.count;
    for (uint32 index = 0; index < held.count; ++index) {
        bound.effects[index] = held.effects[index];
    }

    bound.bypassMask = chain->bypassMask;
    bound.playTails = chain->playTails;
    return bound;
}

void AudioDeviceContext::ReleaseVoiceEffects(uint32 voice) noexcept {
    VoiceEffectChain& held = voiceEffects_[voice];
    for (uint32 index = 0; index < held.count; ++index) {
        // 믹서가 voice를 놓으면 효과의 묶음도 풀려 바로 놓인다.
        auto released = mixer_.ReleaseEffect(held.effects[index]);
        if (!released) {
            Log::Error(LogAudioVoiceEffects, "Voice effect release failed ({Error})",
                       ErrorCodeName(released.Error()));
        }

        --stats_.liveVoiceEffects;
    }

    held = VoiceEffectChain{};
}

void AudioDeviceContext::WarnSoundEffectTableFull() noexcept {
    if (soundEffectTableWarned_) {
        return;
    }

    soundEffectTableWarned_ = true;
    Log::Warning(LogAudioVoiceEffects,
                 "Sound effect update table is full ({Limit} entries); the oldest update is "
                 "forgotten for snapshots made before it",
                 MaxSoundEffectUpdates);
}

void AudioDeviceContext::ApplyUpdateSoundEffectPreset(const ControlCommand& command) noexcept {
    const SoundEffectValue& value = command.soundEffects.Get()->entries[0];
    bool replaced = false;
    SoundEffectPresetUpdate* update = engine_audio_detail::FindUpdateEntry(
        soundEffectPresets_, MaxSoundEffectUpdates,
        [&](const SoundEffectPresetUpdate& entry) noexcept {
            return entry.value.presetKey == value.presetKey;
        },
        replaced);
    if (update != nullptr) {
        update->serial = command.effectSerial;
        update->value = value;
    }

    if (replaced) {
        WarnSoundEffectTableFull();
    }

    for (const VoiceEffectChain& held : voiceEffects_) {
        for (uint32 index = 0; index < held.count; ++index) {
            if (held.presetKeys[index] != value.presetKey) {
                continue;
            }

            if (auto published = mixer_.PublishEffectParams(held.effects[index], value.params);
                !published) {
                Log::Error(LogAudioVoiceEffects, "Sound effect value was rejected ({Error})",
                           ErrorCodeName(published.Error()));
            }
        }
    }
}

void AudioDeviceContext::ApplyUpdateSoundEffectChain(const ControlCommand& command) noexcept {
    const SoundEffectChainValue& chain = *command.soundEffects.Get();
    bool replaced = false;
    SoundEffectChainUpdate* update = engine_audio_detail::FindUpdateEntry(
        soundEffectChains_, MaxSoundEffectUpdates,
        [&](const SoundEffectChainUpdate& entry) noexcept {
            return entry.chain.Get()->chainKey == chain.chainKey;
        },
        replaced);
    if (update != nullptr) {
        update->serial = command.effectSerial;
        update->valueSerial = chain.serial != 0 ? chain.serial : command.effectSerial;
        update->chain = command.soundEffects;
    }

    if (replaced) {
        WarnSoundEffectTableFull();
    }

    // 구성이 같은 소리에는 bypass를 바로 보낸다. 다르면 다음 재생부터 걸린다.
    for (uint32 voice = 0; voice < voiceEffects_.Size(); ++voice) {
        const VoiceEffectChain& held = voiceEffects_[voice];
        bool same = held.chainKey == chain.chainKey && held.count == chain.count;
        for (uint32 index = 0; same && index < held.count; ++index) {
            same = held.presetKeys[index] == chain.entries[index].presetKey;
        }

        const uint32 owner = voiceOwners_[voice];
        if (same && held.count != 0 && owner != 0) {
            (void)mixer_.PublishVoiceEffectBypass(records_[owner - 1].voice, chain.bypassMask);
        }
    }
}

void AudioDeviceContext::CollectSourceEnded(uint64 now) noexcept {
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        if (record.state != RecordState::Submitted || !record.playsTail || record.sourceEnded) {
            continue;
        }

        auto status = mixer_.QueryVoice(record.voice);
        if (!status || !status.Value().sourceEnded) {
            continue;
        }

        record.sourceEnded = true;
        record.tailFadeLevel = record.fader.At(RecordNow(record, now));
        // 메아리가 남았다고 새 재생을 막지 않는다.
        LeaveConcurrencyGroups(slot, now);
    }
}

void AudioDeviceContext::CutTail(Record& record) noexcept {
    record.tailCut = true;
    record.stopFade = MinStopFadeFrames;
    (void)mixer_.RequestStop(record.voice, MinStopFadeFrames, audio::AudioStopTail::Cut);
}

void AudioDeviceContext::TrimTails() noexcept {
    const uint32 headroom = mixer_.Config().maxVoices > maxActiveVoices_
                                ? mixer_.Config().maxVoices - maxActiveVoices_
                                : 0;
    // 여유가 하나뿐이어도 꼬리 하나는 둔다. 새 소리가 그 자리를 쓸 때는 CutStoppingVoice가 먼저
    // 끊는다.
    const uint32 limit = headroom > 1 ? headroom / 2 : headroom;
    uint32 tails = 0;
    for (const Record& record : records_) {
        tails += record.sourceEnded && !record.tailCut ? 1u : 0u;
    }

    // 넘친 수는 묶음마다 몇 개뿐이라 하나씩 고른다.
    for (; tails > limit; --tails) {
        Record* quietest = nullptr;
        for (Record& record : records_) {
            if (record.sourceEnded && !record.tailCut &&
                (quietest == nullptr || record.weight < quietest->weight ||
                 (record.weight == quietest->weight && record.sequence < quietest->sequence))) {
                quietest = &record;
            }
        }

        CutTail(*quietest);
        ++stats_.tailCuts;
    }
}

} // namespace rocks
