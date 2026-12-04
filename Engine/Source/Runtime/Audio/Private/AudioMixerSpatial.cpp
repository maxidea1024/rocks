#include "AudioMixerInternal.h"

#include <Audio/AudioMixer.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::audio::AudioSpatializerRegistry)

// 믹서의 공간화 plugin·앰비소닉 부분이다(Docs/Design/AudioSystem 3.55절 AU10d — UE
// IAudioSpatialization·SoundFieldRendering 대응). 제어 쪽(plugin 초기화·공간 seqlock 출판·plan 형식
// 검사)과 RT 쪽(plugin hook·인코드·decode)이 함께 있다. 스레드 경계는 AudioMixer.h 머리 주석과
// 같다.
namespace rocks::audio {

namespace {

// plan 게시 scratch에서 links에 없는 칸이다(AudioMixerBuses.cpp BusNoLink와 같은 값).
constexpr uint32 FormatNoLink = NumericLimits<uint32>::Max();

// 공간 seqlock 머리 word 색인(generation·순번)과 머리 word 수다.
enum SpatialHeaderWord : uint32 {
    SpatialHeaderGeneration,
    SpatialHeaderSequenceLow,
    SpatialHeaderSequenceHigh,
    SpatialHeaderWordCount
};

// 공간 seqlock을 RT가 한 블록에 다시 읽는 횟수 상한이다(넘으면 지난 값 — spatialParamsStale).
constexpr uint32 MaxSpatialReadAttempts = 4;

// 위치·회전 성분 수다.
constexpr uint32 SpatialVectorFloats = 3;
constexpr uint32 SpatialRotationFloats = 4;

// clip 채널 위치의 방위각(도 — Panner 위치표와 같은 값, 3.50절)이다. 방향이 없는 칸(LFE, mono가
// 아닌 원천의 C — UE 인코더와 같다)은 거짓이다.
bool ClipChannelAzimuth(ChannelLayout layout, uint32 channel, float& azimuth) noexcept {
    switch (ChannelAt(layout, channel)) {
    case AudioChannel::FrontLeft:
        azimuth = layout == ChannelLayout::Stereo ? 270.0f : 330.0f;
        return true;
    case AudioChannel::FrontRight:
        azimuth = layout == ChannelLayout::Stereo ? 90.0f : 30.0f;
        return true;
    case AudioChannel::FrontCenter:
        azimuth = 0.0f;
        return layout == ChannelLayout::Mono;
    case AudioChannel::SideLeft:
        azimuth = 250.0f;
        return true;
    case AudioChannel::SideRight:
        azimuth = 110.0f;
        return true;
    case AudioChannel::BackLeft:
        azimuth = 210.0f;
        return true;
    case AudioChannel::BackRight:
        azimuth = 150.0f;
        return true;
    case AudioChannel::LowFrequency:
    case AudioChannel::None:
        return false;
    }

    return false;
}

void PackSpatialVector(const Vec3& value, float*& out) noexcept {
    *out++ = value.x;
    *out++ = value.y;
    *out++ = value.z;
}

void PackSpatialRotation(const Quat& value, float*& out) noexcept {
    *out++ = value.x;
    *out++ = value.y;
    *out++ = value.z;
    *out++ = value.w;
}

Vec3 UnpackSpatialVector(const float*& in) noexcept {
    const Vec3 value(in[0], in[1], in[2]);
    in += SpatialVectorFloats;
    return value;
}

Quat UnpackSpatialRotation(const float*& in) noexcept {
    const Quat value(in[0], in[1], in[2], in[3]);
    in += SpatialRotationFloats;
    return value;
}

// AudioSpatialParams의 float 수다(AudioMixer::SpatialParamFloats와 묶는다).
constexpr uint32 SpatialPackedFloats = SpatialVectorFloats * 5 + SpatialRotationFloats * 3 + 3;

void PackSpatialParams(const AudioSpatialParams& params, float* out) noexcept {
    PackSpatialVector(params.listenerPosition, out);
    PackSpatialRotation(params.listenerRotation, out);
    PackSpatialVector(params.emitterPosition, out);
    PackSpatialVector(params.emitterWorldPosition, out);
    PackSpatialRotation(params.emitterWorldRotation, out);
    PackSpatialRotation(params.lastEmitterWorldRotation, out);
    PackSpatialVector(params.leftChannelPosition, out);
    PackSpatialVector(params.rightChannelPosition, out);
    *out++ = params.distance;
    *out++ = params.attenuationDistance;
    *out++ = params.nonSpatializedAmount;
}

AudioSpatialParams UnpackSpatialParams(const float* in) noexcept {
    AudioSpatialParams params;
    params.listenerPosition = UnpackSpatialVector(in);
    params.listenerRotation = UnpackSpatialRotation(in);
    params.emitterPosition = UnpackSpatialVector(in);
    params.emitterWorldPosition = UnpackSpatialVector(in);
    params.emitterWorldRotation = UnpackSpatialRotation(in);
    params.lastEmitterWorldRotation = UnpackSpatialRotation(in);
    params.leftChannelPosition = UnpackSpatialVector(in);
    params.rightChannelPosition = UnpackSpatialVector(in);
    params.distance = in[0];
    params.attenuationDistance = in[1];
    params.nonSpatializedAmount = in[2];
    return params;
}

bool IsFiniteSpatialParams(const AudioSpatialParams& params) noexcept {
    float packed[SpatialPackedFloats] = {};
    PackSpatialParams(params, packed);
    for (const float value : packed) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return params.distance >= 0.0f && params.attenuationDistance >= 0.0f &&
           params.nonSpatializedAmount >= 0.0f && params.nonSpatializedAmount <= 1.0f;
}

} // namespace

using mixer_internal::FloatBits;
using mixer_internal::HighWordShift;
using mixer_internal::LowWordMask;
using mixer_internal::SeqlockWritingBit;
using platform::AtomicLoad;
using platform::AtomicStore;
using platform::AtomicThreadFence;
using platform::MemoryOrder;

// --- 제어 쪽 ---

Result<void> AudioMixer::InitializeSpatial(Allocator& allocator) noexcept {
    const uint32 outputs = OutputChannelCount();
    const uint32 frames = config_.blockFrames;
    spatializer_ = config_.spatializer;
    if (spatializer_ != nullptr) {
        AudioSpatializerInit init;
        init.sampleRate = config_.sampleRate;
        init.blockFrames = frames;
        init.maxVoices = config_.maxVoices;
        init.outputChannels = outputs;
        if (auto initialized = spatializer_->Initialize(init); !initialized) {
            return initialized;
        }

        spatializerMaxChannels_ = spatializer_->MaxChannels();
        if (spatializerMaxChannels_ == 0 || spatializerMaxChannels_ > MaxSpatializerChannels) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        spatializerExternal_ = spatializer_->IsExternalSend();
    }

    PlanarBuffer* const foaScratches[] = {&foaPost_, &foaPre_};
    for (PlanarBuffer* scratch : foaScratches) {
        auto created = PlanarBuffer::TryCreate(FoaChannelCount, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        *scratch = Move(created.Value());
    }

    auto out = PlanarBuffer::TryCreate(SpatializerOutputChannels, frames, allocator);
    if (!out) {
        return Result<void>::Failure(out.Error());
    }

    spatializerOut_ = Move(out.Value());
    if (auto decoded = ComputeFoaDecodeGains(Quat::Identity(), config_.layout, busDecode_);
        !decoded) {
        return decoded;
    }

    // plugin stereo의 FL·FR 위치(stereo 위치표 — 3.55.2절) 인코드와 출력 2D 맵이다.
    for (uint32 side = 0; side < SpatializerOutputChannels; ++side) {
        float azimuth = 0.0f;
        const bool positioned = ClipChannelAzimuth(ChannelLayout::Stereo, side, azimuth);
        ROCKS_ASSERT(positioned);
        (void)positioned;
        if (auto encoded = ComputeFoaEncodeGains(
                azimuth, 0.0f, Span<float>(spatializerEncode_[side], FoaChannelCount));
            !encoded) {
            return encoded;
        }
    }

    return Make2DChannelMap(SpatializerOutputChannels, config_.layout, false, spatializerMap_);
}

Result<void> AudioMixer::ValidatePlanFormats(Span<const AudioBusLink> links,
                                             const AudioBusEffects& masterEffects) const noexcept {
    // planLinkOf_는 PublishBusPlan이 이 검사 전에 채웠다.
    const uint32 slots = static_cast<uint32>(controlBuses_.Size());
    auto isAmbisonic = [&](AudioBusHandle bus) noexcept {
        return bus.index < slots && planLinkOf_[bus.index] != FormatNoLink &&
               links[planLinkOf_[bus.index]].format == AudioBusFormat::Ambisonics;
    };

    auto usesAmbisonicKey = [&](const AudioBusEffects& effects) noexcept {
        const uint32 chains =
            effects.chainCount < MaxBusEffectChains ? effects.chainCount : MaxBusEffectChains;
        for (uint32 chain = 0; chain < chains; ++chain) {
            const AudioBusEffectChain& entry = effects.chains[chain];
            const uint32 count =
                entry.effectCount < MaxBusEffects ? entry.effectCount : MaxBusEffects;
            for (uint32 effect = 0; effect < count; ++effect) {
                if (entry.keys[effect].generation != 0 && isAmbisonic(entry.keys[effect])) {
                    return true;
                }
            }
        }

        return false;
    };

    for (const AudioBusLink& link : links) {
        if (static_cast<uint32>(link.format) > static_cast<uint32>(AudioBusFormat::Ambisonics)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 앰비소닉 버스는 효과 체인(리버브 포함)을 둘 수 없다(UE soundfield effect 대응 없음).
        if (link.format == AudioBusFormat::Ambisonics && link.effects.chainCount != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 스피커 버스는 앰비소닉 부모를 둘 수 없다(스피커 → 장 인코드는 정하지 않았다).
        if (link.format == AudioBusFormat::Speakers && isAmbisonic(link.parent)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 앰비소닉 버스는 dynamics key가 될 수 없다(key는 출력 레이아웃 신호다).
        if (usesAmbisonicKey(link.effects)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (usesAmbisonicKey(masterEffects)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> AudioMixer::PublishSpatialParams(AudioVoiceHandle voice,
                                              const AudioSpatialParams& params) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return checked;
    }

    if (!IsFiniteSpatialParams(params)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WriteSpatialSeqlock(voice, params);
    return Result<void>::Success();
}

void AudioMixer::WriteSpatialSeqlock(AudioVoiceHandle voice,
                                     const AudioSpatialParams& params) noexcept {
    static_assert(SpatialWords == SpatialHeaderWordCount + SpatialParamFloats,
                  "Spatial seqlock must match the SpatialHeaderWord layout");
    static_assert(SpatialParamFloats == SpatialPackedFloats,
                  "Spatial seqlock floats must match the AudioSpatialParams packing");
    SharedVoice& shared = sharedVoices_[voice.index];
    const uint64 sequence = ++nextSequence_;
    uint32 words[SpatialWords] = {};
    words[SpatialHeaderGeneration] = voice.generation;
    words[SpatialHeaderSequenceLow] = static_cast<uint32>(sequence & LowWordMask);
    words[SpatialHeaderSequenceHigh] = static_cast<uint32>(sequence >> HighWordShift);
    float packed[SpatialParamFloats] = {};
    PackSpatialParams(params, packed);
    for (uint32 index = 0; index < SpatialParamFloats; ++index) {
        words[SpatialHeaderWordCount + index] = FloatBits(packed[index]);
    }

    // seqlock 쓰기: version을 홀수로 → release fence → 내용 → version을 짝수로(release).
    const uint32 version = AtomicLoad<MemoryOrder::Relaxed>(&shared.spatialVersion);
    AtomicStore<MemoryOrder::Relaxed>(&shared.spatialVersion, version + 1);
    AtomicThreadFence<MemoryOrder::Release>();
    for (uint32 word = 0; word < SpatialWords; ++word) {
        AtomicStore<MemoryOrder::Relaxed>(&shared.spatialContents[word], words[word]);
    }

    AtomicStore<MemoryOrder::Release>(&shared.spatialVersion, version + 2);
}

// --- RT 쪽: 공간 seqlock·hook ---

bool AudioMixer::ReadSpatialSeqlock(uint32 index, uint32& version, uint32& generation,
                                    uint64& sequence, AudioSpatialParams& params) noexcept {
    // 다른 seqlock과 달리 찢어지면 바로 다시 읽는다(위치가 한 블록 늦는 것보다 낫다 — 3.55.2절).
    const SharedVoice& shared = sharedVoices_[index];
    for (uint32 attempt = 0; attempt < MaxSpatialReadAttempts; ++attempt) {
        const uint32 before = AtomicLoad<MemoryOrder::Acquire>(&shared.spatialVersion);
        if (before == 0) {
            return false;
        }

        if ((before & SeqlockWritingBit) != 0) {
            ++counters_.skippedSeqlockReads;
            continue;
        }

        uint32 words[SpatialWords] = {};
        for (uint32 word = 0; word < SpatialWords; ++word) {
            words[word] = AtomicLoad<MemoryOrder::Relaxed>(&shared.spatialContents[word]);
        }

        if (seqlockReadHook_ != nullptr) {
            seqlockReadHook_(*this, index);
        }

        AtomicThreadFence<MemoryOrder::Acquire>();
        if (AtomicLoad<MemoryOrder::Relaxed>(&shared.spatialVersion) != before) {
            ++counters_.skippedSeqlockReads;
            continue;
        }

        float packed[SpatialParamFloats] = {};
        for (uint32 value = 0; value < SpatialParamFloats; ++value) {
            packed[value] = mixer_internal::BitsFloat(words[SpatialHeaderWordCount + value]);
        }

        version = before;
        generation = words[SpatialHeaderGeneration];
        sequence = (static_cast<uint64>(words[SpatialHeaderSequenceHigh]) << HighWordShift) |
                   words[SpatialHeaderSequenceLow];
        params = UnpackSpatialParams(packed);
        return true;
    }

    return false;
}

void AudioMixer::ApplySpatialSeqlock(uint32 index, VoiceSlot& slot) noexcept {
    const uint32 current = AtomicLoad<MemoryOrder::Relaxed>(&sharedVoices_[index].spatialVersion);
    if (current == 0 || current == slot.lastSpatialVersion) {
        return;
    }

    uint32 version = 0;
    uint32 generation = 0;
    uint64 sequence = 0;
    AudioSpatialParams params;
    if (!ReadSpatialSeqlock(index, version, generation, sequence, params)) {
        // 정해진 횟수 안에 못 읽었다: 지난 값을 쓰고 다음 블록에 다시 본다.
        ++counters_.spatialParamsStale;
        return;
    }

    slot.lastSpatialVersion = version;
    if (generation != slot.generation || sequence <= slot.lastSpatialSequence) {
        return;
    }

    slot.lastSpatialSequence = sequence;
    slot.spatial = params;
}

void AudioMixer::StartSpatializer(uint32 index, VoiceSlot& slot,
                                  const AudioRtCommand& command) noexcept {
    slot.spatialized = false;
    slot.lastSpatialVersion = 0;
    slot.lastSpatialSequence = command.sequence;
    if (!command.spatialize) {
        return;
    }

    // PreparePlay가 검사했다. 손으로 채운 명령은 plugin 없이 패닝한다(계약 위반 방어).
    const ClipSlot& clip = clips_[slot.clipIndex];
    if (spatializer_ == nullptr || clip.desc.channelCount > spatializerMaxChannels_ ||
        clip.signal) {
        ++counters_.clampedParams;
        return;
    }

    // Play보다 뒤 순번으로 출판한 공간 파라미터가 이긴다(라우팅과 같다 — 3.45.5절).
    const SharedVoice& shared = sharedVoices_[index];
    slot.spatial = shared.startSpatial;
    uint32 version = 0;
    uint32 generation = 0;
    uint64 published = 0;
    AudioSpatialParams latest;
    if (ReadSpatialSeqlock(index, version, generation, published, latest)) {
        slot.lastSpatialVersion = version;
        if (generation == slot.generation && published > command.sequence) {
            slot.spatial = latest;
            slot.lastSpatialSequence = published;
        }
    }

    slot.spatialized = true;
    spatializer_->OnInitVoice(index, clip.desc.channelCount, shared.startSpatialSettings);
}

void AudioMixer::ReleaseSpatializer(uint32 index, VoiceSlot& slot) noexcept {
    if (!slot.spatialized) {
        return;
    }

    slot.spatialized = false;
    spatializer_->OnReleaseVoice(index);
}

// --- RT 쪽: 인코드·decode ---

void AudioMixer::ComputeEncodeTargets(
    const AudioVoiceParams& params, uint32 sourceChannels,
    float (&targets)[MaxClipChannels][FoaChannelCount]) const noexcept {
    if (params.panMode == AudioPanMode::Soundfield) {
        // 장 회전 T(f = T·a — 3.55.3절): 원본 채널 j → FOA k 이득은 T[k][j]다.
        auto field = MakeFoaFieldRotation(params.soundfieldRotation);
        ROCKS_ASSERT(field);
        for (uint32 source = 0; source < FoaChannelCount; ++source) {
            for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
                targets[source][channel] = field.Value().m[channel][source];
            }
        }

        return;
    }

    if (params.panMode == AudioPanMode::Azimuth) {
        // 원본 채널마다 제 방위각과 공통 앙각이다(stereo는 L·R — 3.42.6절).
        for (uint32 source = 0; source < sourceChannels; ++source) {
            const float azimuth = source == 0 ? params.azimuthDegrees : params.rightAzimuthDegrees;
            const bool encoded =
                ComputeFoaEncodeGains(azimuth, params.elevationDegrees,
                                      Span<float>(targets[source], FoaChannelCount))
                    .IsOk();
            ROCKS_ASSERT(encoded);
            (void)encoded;
        }

        return;
    }

    // 2D: clip 배치의 기본 채널 위치(LFE·mono가 아닌 원천의 C 제외).
    ChannelLayout layout = ChannelLayout::Mono;
    const bool known = ClipLayoutForChannels(sourceChannels, layout);
    ROCKS_ASSERT(known);
    (void)known;
    for (uint32 source = 0; source < sourceChannels; ++source) {
        float azimuth = 0.0f;
        if (!ClipChannelAzimuth(layout, source, azimuth)) {
            continue;
        }

        const bool encoded =
            ComputeFoaEncodeGains(azimuth, 0.0f, Span<float>(targets[source], FoaChannelCount))
                .IsOk();
        ROCKS_ASSERT(encoded);
        (void)encoded;
    }
}

void AudioMixer::EncodeFoa(const VoiceSlot& slot, const PlanarView& source,
                           const PlanarView& foa) const noexcept {
    Clear(foa);
    for (uint32 from = 0; from < source.channelCount; ++from) {
        for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
            GainRamp gain = slot.encodeGains[from][channel];
            if (gain.Current() == 0.0f && gain.Target() == 0.0f) {
                continue;
            }

            gain.MixAdd(source.channels[from], foa.channels[channel], foa.frameCount);
        }
    }
}

void AudioMixer::EncodeSpatializerFoa(const PlanarView& stereo,
                                      const PlanarView& foa) const noexcept {
    Clear(foa);
    for (uint32 side = 0; side < SpatializerOutputChannels; ++side) {
        const float* from = stereo.channels[side];
        for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
            const float gain = spatializerEncode_[side][channel];
            if (gain == 0.0f) {
                continue;
            }

            float* to = foa.channels[channel];
            for (uint32 frame = 0; frame < foa.frameCount; ++frame) {
                to[frame] += gain * from[frame];
            }
        }
    }
}

void AudioMixer::DecodeAmbisonicBus(const PlanarView& field,
                                    const PlanarView& parent) const noexcept {
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        const float* from = field.channels[channel];
        for (uint32 output = 0; output < parent.channelCount; ++output) {
            const float gain = busDecode_.gains[channel][output];
            if (gain == 0.0f) {
                continue;
            }

            float* to = parent.channels[output];
            for (uint32 frame = 0; frame < field.frameCount; ++frame) {
                to[frame] += gain * from[frame];
            }
        }
    }
}

} // namespace rocks::audio
