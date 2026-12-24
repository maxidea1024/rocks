#include "AudioMixerInternal.h"

#include <Audio/AudioMixer.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>

// 믹서 신호 버스다(Docs/Design/AudioSystem 3.54.3절 AU10c1 — UE FMixerAudioBus·FEnvelopeFollower):
// 칸(블록 버퍼 둘 — 이번 블록·다음 블록 이월), voice 신호 send 세 지점, 신호 버스 원본 voice, 블록
// 끝 envelope follower.
namespace rocks::audio {

namespace {

// UE FEnvelopeFollower analog 시정수(EnvelopeFollower.h:32–33 — exp(−1000·TC / (ms·rate)))다.
constexpr double SignalFollowerAnalogTimeConstant = 1.00239;
constexpr double SignalMillisecondsPerSecond = 1000.0;
// 놓은 칸을 다시 잡기 전에 기다리는 블록 수다(RT가 옛 send·읽기를 마칠 시간).
constexpr uint64 SignalBusReuseBlocks = 2;

bool IsSignalBusChannelCount(uint32 channels) noexcept {
    return channels == 1 || channels == 2 || channels == 4 || channels == 6 || channels == 8;
}

ChannelLayout SignalLayoutOf(uint32 channels) noexcept {
    switch (channels) {
    case 1:
        return ChannelLayout::Mono;
    case 2:
        return ChannelLayout::Stereo;
    case 4:
        return ChannelLayout::Quad;
    case 6:
        return ChannelLayout::Surround51;
    default:
        return ChannelLayout::Surround71;
    }
}

bool IsSignalSendCutoff(float hz) noexcept {
    return math::IsFinite(hz) && hz >= MinSendFilterHz && hz <= MaxSendFilterHz;
}

float SignalFollowerCoefficient(float seconds, uint32 sampleRate) noexcept {
    const double milliseconds = static_cast<double>(seconds) * SignalMillisecondsPerSecond;
    return static_cast<float>(platform::PlatformMath::Exp(
        -SignalMillisecondsPerSecond * SignalFollowerAnalogTimeConstant /
        (milliseconds * static_cast<double>(sampleRate))));
}

} // namespace

Result<void> AudioMixer::InitializeSignalBuses(Allocator& allocator, uint32 frames) noexcept {
    if (!controlSignalBuses_.TryResize(MaxSignalBuses) ||
        !sharedSignalBuses_.TryResize(MaxSignalBuses) ||
        !rtSignalBuses_.TryResize(MaxSignalBuses) ||
        !signalBuffers_.TryResize(MaxSignalBuses * 2) ||
        !controlFollowers_.TryResize(MaxSignalBusFollowers) ||
        !sharedFollowers_.TryResize(MaxSignalBusFollowers) ||
        !rtFollowers_.TryResize(MaxSignalBusFollowers) ||
        !controlPatches_.TryResize(MaxSignalPatches) ||
        !sharedPatches_.TryResize(MaxSignalPatches)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (PlanarBuffer& buffer : signalBuffers_) {
        auto created = PlanarBuffer::TryCreate(MaxSignalBusChannels, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        buffer = Move(created.Value());
    }

    auto pre = PlanarBuffer::TryCreate(MaxClipChannels, MaxBlockFrames, allocator);
    auto send = PlanarBuffer::TryCreate(MaxSignalBusChannels, MaxBlockFrames, allocator);
    if (!pre || !send) {
        return Result<void>::Failure(!pre ? pre.Error() : send.Error());
    }

    signalPreScratch_ = Move(pre.Value());
    signalSendScratch_ = Move(send.Value());
    return Result<void>::Success();
}

// --- 제어 쪽 ---

Result<AudioSignalBusHandle> AudioMixer::AcquireSignalBus(uint32 channels) noexcept {
    using Acquired = Result<AudioSignalBusHandle>;
    if (!IsSignalBusChannelCount(channels)) {
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 completed = CompletedMixFrame();
    const uint64 reuseFrames = SignalBusReuseBlocks * config_.blockFrames;
    for (uint32 index = 0; index < controlSignalBuses_.Size(); ++index) {
        ControlSignalBus& bus = controlSignalBuses_[index];
        if (bus.acquired ||
            (bus.releasedMixFrame != 0 && completed < bus.releasedMixFrame + reuseFrames)) {
            continue;
        }

        bus.acquired = true;
        bus.channels = channels;
        SharedSignalBus& shared = sharedSignalBuses_[index];
        // 채널을 먼저 쓰고 generation을 release로 게시한다(RT는 generation을 acquire로 읽는다).
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.channels, channels);
        platform::AtomicStore<platform::MemoryOrder::Release>(&shared.generation, bus.generation);
        return Acquired::Success(AudioSignalBusHandle{index, bus.generation});
    }

    return Acquired::Failure(ErrorCode::CapacityExceeded);
}

Result<void> AudioMixer::ReleaseSignalBus(AudioSignalBusHandle bus) noexcept {
    if (bus.index >= controlSignalBuses_.Size() || !controlSignalBuses_[bus.index].acquired ||
        controlSignalBuses_[bus.index].generation != bus.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    for (const ClipSlot& clip : clips_) {
        if (clip.registered && clip.signal && clip.signalBus == bus) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    for (const ControlFollower& follower : controlFollowers_) {
        if (follower.acquired && follower.bus == bus.index) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    ControlSignalBus& slot = controlSignalBuses_[bus.index];
    slot.acquired = false;
    slot.channels = 0;
    slot.generation = mixer_internal::NextGeneration(slot.generation);
    slot.releasedMixFrame = CompletedMixFrame() + config_.blockFrames;
    platform::AtomicStore<platform::MemoryOrder::Release>(&sharedSignalBuses_[bus.index].generation,
                                                          0u);
    return Result<void>::Success();
}

Result<AudioClipId> AudioMixer::RegisterSignalClip(const AudioSignalClipDesc& desc) noexcept {
    using Registered = Result<AudioClipId>;
    if (desc.bus.index >= controlSignalBuses_.Size() ||
        !controlSignalBuses_[desc.bus.index].acquired ||
        controlSignalBuses_[desc.bus.index].generation != desc.bus.generation) {
        return Registered::Failure(ErrorCode::StaleHandle);
    }

    if (desc.channelCount != 1 && desc.channelCount != 2) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 busChannels = controlSignalBuses_[desc.bus.index].channels;
    ChannelMapMatrix map;
    if (auto made = Make2DChannelMap(busChannels, SignalLayoutOf(desc.channelCount), false, map);
        !made) {
        return Registered::Failure(made.Error());
    }

    for (uint32 index = 0; index < clips_.Size(); ++index) {
        ClipSlot& slot = clips_[index];
        if (slot.registered) {
            continue;
        }

        // 원본 위치가 없다: 무한이면 1 frame loop, 유한이면 frameCount non-loop(자연 끝)다.
        slot.desc = AudioClipDesc{};
        slot.desc.channelCount = desc.channelCount;
        slot.desc.frameCount = desc.frameCount == 0 ? 1u : desc.frameCount;
        slot.desc.sampleRate = config_.sampleRate;
        slot.signal = true;
        slot.signalLoop = desc.frameCount == 0;
        slot.signalBus = desc.bus;
        slot.signalBusChannels = busChannels;
        slot.signalMap = map;
        slot.registered = true;
        slot.users = 0;
        return Registered::Success(AudioClipId{index, slot.generation});
    }

    return Registered::Failure(ErrorCode::CapacityExceeded);
}

Result<void>
AudioMixer::ValidateSignalFollower(const AudioSignalFollowerSettings& settings) const noexcept {
    if (settings.bus.index >= controlSignalBuses_.Size() ||
        !controlSignalBuses_[settings.bus.index].acquired ||
        controlSignalBuses_[settings.bus.index].generation != settings.bus.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!math::IsFinite(settings.attackSeconds) || !math::IsFinite(settings.releaseSeconds) ||
        !math::IsFinite(settings.gain) || !(settings.attackSeconds > 0.0f) ||
        !(settings.releaseSeconds > 0.0f) || settings.gain < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void AudioMixer::PublishSignalFollower(uint32 index,
                                       const AudioSignalFollowerSettings& settings) noexcept {
    SharedFollower& shared = sharedFollowers_[index];
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.busIndex, settings.bus.index);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.busGeneration,
                                                          settings.bus.generation);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(
        &shared.attackBits, mixer_internal::FloatBits(SignalFollowerCoefficient(
                                settings.attackSeconds, config_.sampleRate)));
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(
        &shared.releaseBits, mixer_internal::FloatBits(SignalFollowerCoefficient(
                                 settings.releaseSeconds, config_.sampleRate)));
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.gainBits,
                                                          mixer_internal::FloatBits(settings.gain));
}

Result<AudioSignalFollowerHandle>
AudioMixer::AcquireSignalFollower(const AudioSignalFollowerSettings& settings) noexcept {
    using Acquired = Result<AudioSignalFollowerHandle>;
    if (auto valid = ValidateSignalFollower(settings); !valid) {
        return Acquired::Failure(valid.Error());
    }

    for (uint32 index = 0; index < controlFollowers_.Size(); ++index) {
        ControlFollower& follower = controlFollowers_[index];
        if (follower.acquired) {
            continue;
        }

        follower.acquired = true;
        follower.bus = settings.bus.index;
        PublishSignalFollower(index, settings);
        SharedFollower& shared = sharedFollowers_[index];
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.valueBits, 0u);
        platform::AtomicStore<platform::MemoryOrder::Release>(&shared.generation,
                                                              follower.generation);
        return Acquired::Success(AudioSignalFollowerHandle{index, follower.generation});
    }

    return Acquired::Failure(ErrorCode::CapacityExceeded);
}

Result<void>
AudioMixer::UpdateSignalFollower(AudioSignalFollowerHandle follower,
                                 const AudioSignalFollowerSettings& settings) noexcept {
    if (follower.index >= controlFollowers_.Size() || !controlFollowers_[follower.index].acquired ||
        controlFollowers_[follower.index].generation != follower.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto valid = ValidateSignalFollower(settings); !valid) {
        return valid;
    }

    controlFollowers_[follower.index].bus = settings.bus.index;
    PublishSignalFollower(follower.index, settings);
    return Result<void>::Success();
}

Result<void> AudioMixer::ReleaseSignalFollower(AudioSignalFollowerHandle follower) noexcept {
    if (follower.index >= controlFollowers_.Size() || !controlFollowers_[follower.index].acquired ||
        controlFollowers_[follower.index].generation != follower.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ControlFollower& slot = controlFollowers_[follower.index];
    slot.acquired = false;
    slot.generation = mixer_internal::NextGeneration(slot.generation);
    platform::AtomicStore<platform::MemoryOrder::Release>(
        &sharedFollowers_[follower.index].generation, 0u);
    return Result<void>::Success();
}

Result<AudioSignalPatchHandle>
AudioMixer::AcquireSignalPatch(const AudioSignalPatchDesc& desc) noexcept {
    using Acquired = Result<AudioSignalPatchHandle>;
    if (desc.ring == nullptr || static_cast<uint32>(desc.direction) >
                                    static_cast<uint32>(AudioSignalPatchDirection::Output)) {
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.direction == AudioSignalPatchDirection::Output) {
        if (desc.ring->Channels() != OutputChannelCount()) {
            return Acquired::Failure(ErrorCode::InvalidArgument);
        }
    } else if (desc.bus.index >= controlSignalBuses_.Size() ||
               !controlSignalBuses_[desc.bus.index].acquired ||
               controlSignalBuses_[desc.bus.index].generation != desc.bus.generation) {
        return Acquired::Failure(ErrorCode::StaleHandle);
    }

    const uint64 completed = CompletedMixFrame();
    const uint64 reuseFrames = SignalBusReuseBlocks * config_.blockFrames;
    for (uint32 index = 0; index < controlPatches_.Size(); ++index) {
        ControlPatch& patch = controlPatches_[index];
        if (patch.acquired ||
            (patch.releasedMixFrame != 0 && completed < patch.releasedMixFrame + reuseFrames)) {
            continue;
        }

        patch.acquired = true;
        SharedPatch& shared = sharedPatches_[index];
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.busIndex, desc.bus.index);
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.busGeneration,
                                                              desc.bus.generation);
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.direction,
                                                              static_cast<uint32>(desc.direction));
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.ring, desc.ring);
        platform::AtomicStore<platform::MemoryOrder::Release>(&shared.generation, patch.generation);
        return Acquired::Success(AudioSignalPatchHandle{index, patch.generation});
    }

    return Acquired::Failure(ErrorCode::CapacityExceeded);
}

Result<uint64> AudioMixer::ReleaseSignalPatch(AudioSignalPatchHandle patch) noexcept {
    if (patch.index >= controlPatches_.Size() || !controlPatches_[patch.index].acquired ||
        controlPatches_[patch.index].generation != patch.generation) {
        return Result<uint64>::Failure(ErrorCode::StaleHandle);
    }

    ControlPatch& slot = controlPatches_[patch.index];
    slot.acquired = false;
    slot.generation = mixer_internal::NextGeneration(slot.generation);
    slot.releasedMixFrame = CompletedMixFrame() + config_.blockFrames;
    platform::AtomicStore<platform::MemoryOrder::Release>(&sharedPatches_[patch.index].generation,
                                                          0u);
    return Result<uint64>::Success(slot.releasedMixFrame +
                                   SignalBusReuseBlocks * config_.blockFrames);
}

float AudioMixer::SignalFollowerValue(AudioSignalFollowerHandle follower) const noexcept {
    if (follower.index >= sharedFollowers_.Size()) {
        return 0.0f;
    }

    const SharedFollower& shared = sharedFollowers_[follower.index];
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.generation) !=
        follower.generation) {
        return 0.0f;
    }

    return mixer_internal::BitsFloat(
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.valueBits));
}

Result<void> AudioMixer::ValidateSignalSends(const AudioVoiceRoute& route) const noexcept {
    if (route.signalSendCount > MaxSignalBusSends) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < route.signalSendCount; ++index) {
        const AudioSignalSend& send = route.signalSends[index];
        const bool validStage = static_cast<uint32>(send.stage) <=
                                static_cast<uint32>(AudioSignalStage::PostAttenuation);
        if (send.bus.index >= controlSignalBuses_.Size() ||
            !controlSignalBuses_[send.bus.index].acquired ||
            controlSignalBuses_[send.bus.index].generation != send.bus.generation || !validStage ||
            !math::IsFinite(send.level) || send.level < 0.0f || send.level > MaxVoiceGain ||
            (send.lowPassEnabled && !IsSignalSendCutoff(send.lowPassCutoffHz)) ||
            (send.highPassEnabled && !IsSignalSendCutoff(send.highPassCutoffHz))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (route.signalSends[earlier].bus == send.bus &&
                route.signalSends[earlier].stage == send.stage) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// --- RT 쪽 ---

bool AudioMixer::ResolveSignalBus(AudioSignalBusHandle bus) noexcept {
    if (bus.index >= rtSignalBuses_.Size()) {
        return false;
    }

    RtSignalBus& rt = rtSignalBuses_[bus.index];
    return rt.generation != 0 && rt.generation == bus.generation;
}

void AudioMixer::BeginSignalBlock() noexcept {
    // 블록 시작: 새로 잡은 칸은 두 버퍼를 비우고, 산 칸은 이월 버퍼를 이번 블록으로 돌린다.
    for (uint32 index = 0; index < rtSignalBuses_.Size(); ++index) {
        RtSignalBus& rt = rtSignalBuses_[index];
        const SharedSignalBus& shared = sharedSignalBuses_[index];
        const uint32 generation =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.generation);
        if (generation != rt.generation) {
            rt.generation = generation;
            rt.channels = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.channels);
            rt.current = 0;
            signalBuffers_[index * 2].Clear();
            signalBuffers_[index * 2 + 1].Clear();
            continue;
        }

        if (generation == 0) {
            continue;
        }

        rt.current ^= 1u;
        signalBuffers_[index * 2 + (rt.current ^ 1u)].Clear();
    }
}

bool AudioMixer::IsSignalVoice(const VoiceSlot& slot) const noexcept {
    return clips_[slot.clipIndex].signal;
}

bool AudioMixer::HasSignalSend(const VoiceSlot& slot, AudioSignalStage stage) const noexcept {
    for (const SignalSendSlot& send : slot.signalSends) {
        if (send.used && send.stage == stage) {
            return true;
        }
    }

    return false;
}

void AudioMixer::FillSignalInput(const VoiceSlot& slot, const PlanarView& voice,
                                 uint32 offset) noexcept {
    const ClipSlot& clip = clips_[slot.clipIndex];
    Clear(voice);
    if (!ResolveSignalBus(clip.signalBus)) {
        ++counters_.staleSignalBusUses;
        return;
    }

    // 이번 블록 버퍼의 같은 구간을 버스 채널 → voice 채널 2D 맵으로 읽는다(UE SM 2658–2692).
    const RtSignalBus& rt = rtSignalBuses_[clip.signalBus.index];
    const PlanarView bus = signalBuffers_[clip.signalBus.index * 2 + rt.current].View();
    const uint32 busChannels =
        rt.channels < clip.signalBusChannels ? rt.channels : clip.signalBusChannels;
    for (uint32 source = 0; source < busChannels; ++source) {
        const float* from = bus.channels[source] + offset;
        for (uint32 target = 0; target < voice.channelCount; ++target) {
            const float gain = clip.signalMap.gains[source][target];
            if (gain == 0.0f) {
                continue;
            }

            float* to = voice.channels[target];
            for (uint32 frame = 0; frame < voice.frameCount; ++frame) {
                to[frame] += gain * from[frame];
            }
        }
    }
}

void AudioMixer::MixSignalSends(VoiceSlot& slot, const PlanarView& source, AudioSignalStage stage,
                                uint32 offset, uint32 frames) noexcept {
    // 신호 버스 원본 voice의 send는 다음 블록 버퍼에 더한다(재생 voice 사이는 단마다 한 블록 —
    // 순서와 무관하게 결정적, 3.54.3절).
    const bool nextBlock = IsSignalVoice(slot);
    for (SignalSendSlot& send : slot.signalSends) {
        if (!send.used || send.stage != stage) {
            continue;
        }

        if (!ResolveSignalBus(send.bus)) {
            ++counters_.staleSignalBusUses;
            send.level.Advance(frames);
            continue;
        }

        if (!send.level.IsRamping() && send.level.Current() == 0.0f) {
            continue;
        }

        PlanarView input = source;
        if (send.lowPassEnabled || send.highPassEnabled) {
            const PlanarView filtered =
                mixer_internal::WithChannels(signalSendScratch_.View(frames), source.channelCount);
            mixer_internal::CopyView(filtered, source);
            if (send.lowPassEnabled) {
                send.lowPass.Process(filtered);
            }

            if (send.highPassEnabled) {
                send.highPass.Process(filtered);
            }

            input = filtered;
        }

        const RtSignalBus& rt = rtSignalBuses_[send.bus.index];
        const PlanarView bus =
            signalBuffers_[send.bus.index * 2 + (nextBlock ? (rt.current ^ 1u) : rt.current)]
                .View();
        // 라우팅을 적용한 때 RT가 아직 그 버스를 보지 못했으면(같은 블록에 잡은 칸) 채널 맵을 지금
        // 버스 채널로 다시 만든다(RT 할당 없음).
        if (send.busChannels != rt.channels || send.mapSourceChannels != source.channelCount) {
            send.busChannels = rt.channels;
            send.mapSourceChannels = source.channelCount;
            (void)Make2DChannelMap(source.channelCount, SignalLayoutOf(rt.channels), false,
                                   send.map);
        }

        const uint32 busChannels = rt.channels;
        for (uint32 from = 0; from < input.channelCount; ++from) {
            for (uint32 to = 0; to < busChannels; ++to) {
                const float gain = send.map.gains[from][to];
                if (gain == 0.0f) {
                    continue;
                }

                // send level ramp는 채널마다 같은 시작 상태의 사본으로 곱한다(MixBus send와 같다).
                GainRamp level = send.level;
                float* destination = bus.channels[to] + offset;
                const float* samples = input.channels[from];
                for (uint32 frame = 0; frame < frames; ++frame) {
                    signalSendScratch_.Channel(MaxSignalBusChannels - 1)[frame] =
                        samples[frame] * gain;
                }

                level.MixAdd(signalSendScratch_.Channel(MaxSignalBusChannels - 1), destination,
                             frames);
            }
        }

        send.level.Advance(frames);
        if (send.removing && !send.level.IsRamping()) {
            send.Clear();
        }
    }
}

void AudioMixer::AdvanceSignalSends(VoiceSlot& slot, uint32 frames) noexcept {
    for (SignalSendSlot& send : slot.signalSends) {
        if (send.used) {
            send.level.Advance(frames);
            if (send.removing && !send.level.IsRamping()) {
                send.Clear();
            }
        }
    }
}

void AudioMixer::ApplySignalRoute(VoiceSlot& slot, const AudioVoiceRoute& route,
                                  bool immediate) noexcept {
    const uint32 sourceChannels = clips_[slot.clipIndex].desc.channelCount;
    bool kept[MaxSignalBusSends] = {};
    const uint32 count =
        route.signalSendCount < MaxSignalBusSends ? route.signalSendCount : MaxSignalBusSends;
    for (uint32 index = 0; index < count; ++index) {
        const AudioSignalSend& want = route.signalSends[index];
        SignalSendSlot* target = nullptr;
        for (uint32 existing = 0; existing < MaxSignalBusSends; ++existing) {
            SignalSendSlot& candidate = slot.signalSends[existing];
            if (candidate.used && candidate.bus == want.bus && candidate.stage == want.stage) {
                target = &candidate;
                kept[existing] = true;
                break;
            }
        }

        if (target == nullptr) {
            for (uint32 free = 0; free < MaxSignalBusSends; ++free) {
                if (!slot.signalSends[free].used) {
                    target = &slot.signalSends[free];
                    kept[free] = true;
                    break;
                }
            }

            if (target == nullptr) {
                ++counters_.staleSignalBusUses;
                continue;
            }

            // 새 칸: 버스 채널은 RT가 본 값(이번 블록 시작), 채널 맵은 원본 → 버스 2D다.
            target->Clear();
            target->used = true;
            target->bus = want.bus;
            target->stage = want.stage;
            const uint32 busChannels = ResolveSignalBus(want.bus)
                                           ? rtSignalBuses_[want.bus.index].channels
                                           : MaxSignalBusChannels;
            target->busChannels = busChannels;
            target->mapSourceChannels = sourceChannels;
            (void)Make2DChannelMap(sourceChannels, SignalLayoutOf(busChannels), false, target->map);
            target->level.Reset(immediate ? want.level : 0.0f);
        }

        target->removing = false;
        if (immediate) {
            target->level.Reset(want.level);
        } else {
            target->level.SetTarget(want.level, DefaultParamRampFrames);
        }

        if (want.lowPassEnabled) {
            if (!target->lowPassEnabled) {
                auto created = OnePoleLowPass::TryCreate(config_.sampleRate, sourceChannels);
                ROCKS_ASSERT(created);
                target->lowPass = created.Value();
                (void)target->lowPass.SetCutoff(want.lowPassCutoffHz, 0);
            } else {
                (void)target->lowPass.SetCutoff(want.lowPassCutoffHz,
                                                immediate ? 0u : DefaultParamRampFrames);
            }
        }

        if (want.highPassEnabled) {
            if (!target->highPassEnabled) {
                auto created = OnePoleHighPass::TryCreate(config_.sampleRate, sourceChannels);
                ROCKS_ASSERT(created);
                target->highPass = created.Value();
                (void)target->highPass.SetCutoff(want.highPassCutoffHz, 0);
            } else {
                (void)target->highPass.SetCutoff(want.highPassCutoffHz,
                                                 immediate ? 0u : DefaultParamRampFrames);
            }
        }

        target->lowPassEnabled = want.lowPassEnabled;
        target->highPassEnabled = want.highPassEnabled;
    }

    // 빠진 send는 0으로 ramp한 뒤 비운다(소리 없는 상태면 바로).
    for (uint32 index = 0; index < MaxSignalBusSends; ++index) {
        SignalSendSlot& send = slot.signalSends[index];
        if (!send.used || kept[index]) {
            continue;
        }

        if (immediate) {
            send.Clear();
            continue;
        }

        send.removing = true;
        send.level.SetTarget(0.0f, DefaultParamRampFrames);
    }
}

void AudioMixer::ProcessSignalFollowers() noexcept {
    const uint32 frames = config_.blockFrames;
    for (uint32 index = 0; index < rtFollowers_.Size(); ++index) {
        SharedFollower& shared = sharedFollowers_[index];
        RtFollower& rt = rtFollowers_[index];
        const uint32 generation =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.generation);
        if (generation == 0) {
            rt.generation = 0;
            continue;
        }

        if (generation != rt.generation) {
            rt = RtFollower{};
            rt.generation = generation;
        }

        // 설정은 도는 중에도 바뀐다(UpdateSignalFollower). envelope은 잇는다.
        const AudioSignalBusHandle target{
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.busIndex),
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.busGeneration)};
        const float attack = mixer_internal::BitsFloat(
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.attackBits));
        const float release = mixer_internal::BitsFloat(
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.releaseBits));
        const float gain = mixer_internal::BitsFloat(
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.gainBits));
        if (!ResolveSignalBus(target)) {
            continue;
        }

        // 표본마다 peak 1극(UE FEnvelopeFollower — 오를 때 attack, 내릴 때 release), 값은 블록 끝의
        // 채널 최댓값이다.
        const RtSignalBus& bus = rtSignalBuses_[target.index];
        if (rt.channels != bus.channels) {
            rt = RtFollower{};
            rt.generation = generation;
            rt.channels = bus.channels;
        }

        const PlanarView view = signalBuffers_[target.index * 2 + bus.current].View();
        float value = 0.0f;
        for (uint32 channel = 0; channel < bus.channels; ++channel) {
            float envelope = rt.envelope[channel];
            const float* samples = view.channels[channel];
            for (uint32 frame = 0; frame < frames; ++frame) {
                const float x = math::Abs(samples[frame]) * gain;
                const float coefficient = x > envelope ? attack : release;
                envelope = coefficient * (envelope - x) + x;
            }

            rt.envelope[channel] = envelope;
            value = envelope > value ? envelope : value;
        }

        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.valueBits,
                                                              mixer_internal::FloatBits(value));
    }
}

void AudioMixer::ProcessSignalPatches() noexcept {
    const uint32 frames = config_.blockFrames;
    for (SharedPatch& shared : sharedPatches_) {
        if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.generation) == 0) {
            continue;
        }

        const uint32 direction =
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.direction);
        if (direction == static_cast<uint32>(AudioSignalPatchDirection::Output)) {
            // 출력이 끝난 뒤 WriteOutputPatches가 쓴다.
            continue;
        }

        AudioSignalPatchRing* ring =
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.ring);
        const AudioSignalBusHandle bus{
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.busIndex),
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.busGeneration)};
        const bool read = direction == static_cast<uint32>(AudioSignalPatchDirection::Read);
        if (!ResolveSignalBus(bus)) {
            if (read) {
                (void)ring->WriteSilence(frames);
            } else {
                (void)ring->Discard(frames);
            }

            continue;
        }

        const RtSignalBus& rt = rtSignalBuses_[bus.index];
        if (read) {
            const PlanarView view = signalBuffers_[bus.index * 2 + rt.current].View();
            (void)ring->Write(view.channels, rt.channels, frames);
            continue;
        }

        // 링에서 꺼낸 만큼(min(링, 버스) 채널) 다음 블록 버퍼에 더한다.
        const uint32 channels = ring->Channels() < rt.channels ? ring->Channels() : rt.channels;
        float* scratch[MaxSignalBusChannels] = {};
        for (uint32 channel = 0; channel < channels; ++channel) {
            scratch[channel] = signalSendScratch_.Channel(channel);
        }

        const uint32 got = ring->Read(scratch, channels, frames);
        const PlanarView next = signalBuffers_[bus.index * 2 + (rt.current ^ 1u)].View();
        for (uint32 channel = 0; channel < channels; ++channel) {
            float* destination = next.channels[channel];
            for (uint32 frame = 0; frame < got; ++frame) {
                destination[frame] += scratch[channel][frame];
            }
        }
    }
}

void AudioMixer::WriteOutputPatches(Span<const float> interleaved) noexcept {
    const uint32 channels = OutputChannelCount();
    const auto frames = static_cast<uint32>(interleaved.Size() / channels);
    for (SharedPatch& shared : sharedPatches_) {
        if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.generation) == 0 ||
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.direction) !=
                static_cast<uint32>(AudioSignalPatchDirection::Output)) {
            continue;
        }

        // 링이 가득하면 링이 버린 블록을 센다.
        (void)platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.ring)
            ->WriteInterleaved(interleaved.Data(), channels, frames);
    }
}

void AudioMixer::MeterSignalBuses() noexcept {
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMetering_) == 0) {
        return;
    }

    const uint64 epoch = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterEpoch_);
    const bool restart = epoch != rtSignalMeterEpoch_;
    rtSignalMeterEpoch_ = epoch;
    for (uint32 index = 0; index < rtSignalBuses_.Size(); ++index) {
        RtSignalBus& rt = rtSignalBuses_[index];
        if (rt.generation == 0) {
            continue;
        }

        if (restart || rt.meterGeneration != rt.generation) {
            rt.meterGeneration = rt.generation;
            rt.peak = 0.0f;
            rt.squares = 0.0;
            rt.meteredSamples = 0;
        }

        const PlanarView view = signalBuffers_[index * 2 + rt.current].View();
        for (uint32 channel = 0; channel < rt.channels; ++channel) {
            const float* samples = view.channels[channel];
            for (uint32 frame = 0; frame < config_.blockFrames; ++frame) {
                const float value = samples[frame];
                rt.peak = math::Max(rt.peak, math::Abs(value));
                rt.squares += static_cast<double>(value) * static_cast<double>(value);
            }
        }

        rt.meteredSamples += static_cast<uint64>(rt.channels) * config_.blockFrames;
        const auto rms =
            static_cast<float>(math::Sqrt(rt.squares / static_cast<double>(rt.meteredSamples)));
        SharedSignalBus& shared = sharedSignalBuses_[index];
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.peakBits,
                                                              mixer_internal::FloatBits(rt.peak));
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.rmsBits,
                                                              mixer_internal::FloatBits(rms));
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.meterGeneration,
                                                              rt.generation);
    }
}

AudioBusMeter AudioMixer::SignalBusMeter(AudioSignalBusHandle bus) const noexcept {
    if (bus.generation == 0 || bus.index >= sharedSignalBuses_.Size()) {
        return {};
    }

    const SharedSignalBus& shared = sharedSignalBuses_[bus.index];
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.meterGeneration) !=
        bus.generation) {
        return {};
    }

    return {.peak = mixer_internal::BitsFloat(
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.peakBits)),
            .rms = mixer_internal::BitsFloat(
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.rmsBits))};
}

} // namespace rocks::audio
