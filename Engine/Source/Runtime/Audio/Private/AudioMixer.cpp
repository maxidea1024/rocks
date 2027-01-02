#include <Audio/AudioMixer.h>

#include "AudioMixerInternal.h"

#include <Audio/AudioStreamRing.h>
#include <Audio/ChannelMap.h>
#include <Audio/Panner.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <Platform/Sync/RealtimeWakeSignal.h>

namespace rocks::audio {

using mixer_internal::BitsFloat;
using mixer_internal::ClampCounted;
using mixer_internal::CopyView;
using mixer_internal::FloatBits;
using mixer_internal::GenerationDelta;
using mixer_internal::HighWordShift;
using mixer_internal::LowWordMask;
using mixer_internal::NextGeneration;
using mixer_internal::PlanBufferCount;
using mixer_internal::PlanWordBufferBits;
using mixer_internal::SeqlockWritingBit;
using mixer_internal::WithChannels;
using platform::AtomicLoad;
using platform::AtomicStore;
using platform::AtomicThreadFence;
using platform::MemoryOrder;

namespace {

// OutputFramesBefore는 MaxBlockFrames에서 멈추므로(그 이상이라는 뜻) 블록 크기가 그보다 작아야 끝
// 판정이 맞다.
static_assert(MaxMixBlockFrames < MaxBlockFrames,
              "Mix blocks must be shorter than the resampler count limit");

// 스트림 refill 수위 = 링 용량 / 이 값이다(3.40.1절 — 절반).
constexpr uint32 StreamRefillDivisor = 2;

// terminal word의 사유 mask다.
constexpr uint64 ReasonMask = NumericLimits<uint8>::Max();

// 정지 mailbox의 아래 word다: 맨 위 bit가 꼬리 자름, 나머지가 fade frame이다(3.72.2절).
constexpr uint32 StopCutBit = 0x80000000u;
constexpr uint32 MaxStopFadeFrames = StopCutBit - 1;

// seqlock 내용 word 색인이다.
enum SeqlockWord : uint32 {
    SeqlockGeneration,
    SeqlockSequenceLow,
    SeqlockSequenceHigh,
    SeqlockGain,
    SeqlockPitch,
    SeqlockPanMode,
    SeqlockAzimuth,
    SeqlockRightAzimuth,
    SeqlockNonSpatialized,
    SeqlockLowPass,
    SeqlockHighPass,
    SeqlockAttenuation,
    SeqlockRampFrames,
    SeqlockElevation,
    SeqlockRotationX,
    SeqlockRotationY,
    SeqlockRotationZ,
    SeqlockRotationW,
    SeqlockOutputGain,
    SeqlockWordCount
};

// pan mode word의 omni 배치 bit 위치·mask와 일시정지 bit 위치다(한 word에 pan mode·omni 배치·
// paused를 함께 담는다 — 3.44.5절).
constexpr uint32 OmniModeShift = 8;
constexpr uint32 PanModeMask = 0xFFu;
constexpr uint32 OmniModeMask = 0xFFu;
constexpr uint32 PausedShift = 16;
constexpr uint32 CenterOnlyShift = 17;

// 읽지 않은 frame seqlock을 제어 쪽이 다시 읽는 횟수 상한이다(쓰는 쪽은 AudioRT라 짧다 — 넘으면
// 이번 조회는 게시값 없음으로 둔다).
constexpr uint32 MaxUnreadReadAttempts = 4;

// 지금 pause gain에서 target까지의 fade 길이다(전체 0→1이 PauseFadeFrames — 3.44.5절).
uint32 PauseRampFrames(float current, float target) noexcept {
    const float distance = math::Abs(target - current);
    return static_cast<uint32>(math::Ceil(distance * static_cast<float>(PauseFadeFrames)));
}

bool IsValidBlockFrames(uint32 frames) noexcept {
    return frames >= MinMixBlockFrames && frames <= MaxMixBlockFrames &&
           (frames & (frames - 1)) == 0;
}

bool IsValidParams(const AudioVoiceParams& params) noexcept {
    return math::IsFinite(params.gain) && params.gain >= 0.0f && params.gain <= MaxVoiceGain &&
           math::IsFinite(params.pitch) && params.pitch >= MinPitch && params.pitch <= MaxPitch &&
           static_cast<uint32>(params.panMode) <= static_cast<uint32>(AudioPanMode::Soundfield) &&
           static_cast<uint32>(params.omniMode) < AudioOmniModeCount &&
           math::IsFinite(params.azimuthDegrees) && math::IsFinite(params.rightAzimuthDegrees) &&
           math::IsFinite(params.elevationDegrees) && math::IsFinite(params.soundfieldRotation.x) &&
           math::IsFinite(params.soundfieldRotation.y) &&
           math::IsFinite(params.soundfieldRotation.z) &&
           math::IsFinite(params.soundfieldRotation.w) &&
           math::IsFinite(params.nonSpatializedAmount) && params.nonSpatializedAmount >= 0.0f &&
           params.nonSpatializedAmount <= 1.0f && math::IsFinite(params.lowPassCutoffHz) &&
           params.lowPassCutoffHz >= 0.0f && math::IsFinite(params.highPassCutoffHz) &&
           params.highPassCutoffHz >= 0.0f && math::IsFinite(params.attenuationGain) &&
           params.attenuationGain >= 0.0f && params.attenuationGain <= MaxAttenuationGain &&
           math::IsFinite(params.outputGain) && params.outputGain >= 0.0f &&
           params.outputGain <= MaxVoiceGain;
}

// loop 구간의 [시작, 끝)이다. 0/0이면 clip 전체다.
void LoopRange(const AudioClipDesc& desc, uint32& begin, uint32& end) noexcept {
    if (desc.loopBegin == 0 && desc.loopEnd == 0) {
        begin = 0;
        end = desc.frameCount;
        return;
    }

    begin = desc.loopBegin;
    end = desc.loopEnd;
}

// 처음 plan(Master 하나)의 일련번호다. 빈 plan 버퍼는 0이라 처음부터 "채택보다 오래됨"이다.
constexpr uint64 InitialPlanSerial = 1;

} // namespace

// SharedVoice의 seqlock 내용 칸과 계수 스냅샷 칸이 정의와 어긋나지 않게 묶는다.
static_assert(sizeof(AudioMixerCounters) % sizeof(uint64) == 0,
              "AudioMixerCounters must hold only uint64 fields");

AudioMixer::AudioMixer(const AudioMixerConfig& config, Allocator& allocator) noexcept
    : config_(config), controlVoices_(allocator), clips_(allocator), generatorOwners_(allocator),
      generatorFifos_(allocator), controlBuses_(allocator), controlEffects_(allocator),
      planLinkOf_(allocator), planOrder_(allocator), planIndegree_(allocator), planDone_(allocator),
      planEffectStamp_(allocator), planKeyBufferOf_(allocator), sharedVoices_(allocator),
      sharedBuses_(allocator), controlSignalBuses_(allocator), sharedSignalBuses_(allocator),
      controlFollowers_(allocator), sharedFollowers_(allocator), controlPatches_(allocator),
      sharedPatches_(allocator), sharedEffects_(allocator), busTailWords_(allocator),
      busMeterWords_(allocator), rtMeterPeak_(allocator), rtMeterSquares_(allocator),
      rtMeterFrames_(allocator), plans_(allocator), voices_(allocator), busInputs_(allocator),
      rtBuses_(allocator), rtSignalBuses_(allocator), signalBuffers_(allocator),
      rtFollowers_(allocator), rtEffects_(allocator), keyBuffers_(allocator) {
}

Result<AudioMixer> AudioMixer::TryCreate(const AudioMixerConfig& config,
                                         Allocator& allocator) noexcept {
    if (!IsValidMixSampleRate(config.sampleRate) ||
        static_cast<uint32>(config.layout) > static_cast<uint32>(ChannelLayout::Surround71) ||
        !IsValidBlockFrames(config.blockFrames) || config.maxVoices == 0 ||
        config.maxVoices > MaxMixerVoices || config.maxClips == 0 ||
        config.maxClips > MaxMixerClips || config.maxBuses == 0 ||
        config.maxBuses > MaxMixerBuses || config.maxEffects == 0 ||
        config.maxEffects > MaxMixerEffects || config.maxVoiceEffects > MaxMixerVoiceEffects ||
        config.maxTailFrames == 0) {
        return Result<AudioMixer>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 outputChannels = ChannelCount(config.layout);
    AudioMixer mixer(config, allocator);
    auto limiter = DynamicsProcessor::TryCreate(config.sampleRate, outputChannels,
                                                config.masterLimiter, allocator);
    if (!limiter) {
        return Result<AudioMixer>::Failure(limiter.Error());
    }

    mixer.limiter_ = Move(limiter.Value());
    if (auto resized = mixer.voices_.TryResize(config.maxVoices); !resized) {
        return Result<AudioMixer>::Failure(resized.Error());
    }

    if (auto resized = mixer.controlVoices_.TryResize(config.maxVoices); !resized) {
        return Result<AudioMixer>::Failure(resized.Error());
    }

    if (auto resized = mixer.sharedVoices_.TryResize(config.maxVoices); !resized) {
        return Result<AudioMixer>::Failure(resized.Error());
    }

    if (auto resized = mixer.clips_.TryResize(config.maxClips); !resized) {
        return Result<AudioMixer>::Failure(resized.Error());
    }

    if (!mixer.generatorOwners_.TryResize(config.maxClips) ||
        !mixer.generatorFifos_.TryResize(config.maxClips)) {
        return Result<AudioMixer>::Failure(ErrorCode::OutOfMemory);
    }

    auto input = PlanarBuffer::TryCreate(MaxClipChannels, MaxBlockFrames, allocator);
    if (!input) {
        return Result<AudioMixer>::Failure(input.Error());
    }

    auto voice = PlanarBuffer::TryCreate(MaxClipChannels, config.blockFrames, allocator);
    if (!voice) {
        return Result<AudioMixer>::Failure(voice.Error());
    }

    auto master = PlanarBuffer::TryCreate(outputChannels, config.blockFrames, allocator);
    if (!master) {
        return Result<AudioMixer>::Failure(master.Error());
    }

    mixer.inputScratch_ = Move(input.Value());
    mixer.voiceScratch_ = Move(voice.Value());
    mixer.master_ = Move(master.Value());
    if (auto buses = mixer.CreateBuses(allocator); !buses) {
        return Result<AudioMixer>::Failure(buses.Error());
    }

    if (auto effects = mixer.CreateEffects(allocator); !effects) {
        return Result<AudioMixer>::Failure(effects.Error());
    }

    if (auto spatial = mixer.InitializeSpatial(allocator); !spatial) {
        return Result<AudioMixer>::Failure(spatial.Error());
    }

    return Result<AudioMixer>::Success(Move(mixer));
}

Result<void> AudioMixer::CreateBuses(Allocator& allocator) noexcept {
    // 버스 테이블·plan 버퍼·scratch를 미리 잡는다(3.45.3절 — 블록 처리와 제어 쪽은 할당하지
    // 않는다).
    const uint32 buses = config_.maxBuses;
    const uint32 outputs = OutputChannelCount();
    const uint32 frames = config_.blockFrames;
    if (auto resized = controlBuses_.TryResize(buses); !resized) {
        return resized;
    }

    if (auto resized = planLinkOf_.TryResize(buses); !resized) {
        return resized;
    }

    if (auto resized = planOrder_.TryResize(buses); !resized) {
        return resized;
    }

    if (auto resized = sharedBuses_.TryResize(buses); !resized) {
        return resized;
    }

    if (auto resized = rtBuses_.TryResize(buses); !resized) {
        return resized;
    }

    if (auto resized = busInputs_.TryResize(buses); !resized) {
        return resized;
    }

    for (uint32 buffer = 0; buffer < PlanBufferCount; ++buffer) {
        if (auto pushed = plans_.TryPushBack(BusPlan(allocator)); !pushed) {
            return pushed;
        }

        BusPlan& plan = plans_[buffer];
        if (auto resized = plan.order.TryResize(buses); !resized) {
            return resized;
        }

        if (auto resized = plan.parent.TryResize(buses); !resized) {
            return resized;
        }

        if (auto resized = plan.generation.TryResize(buses); !resized) {
            return resized;
        }

        if (auto resized = plan.initial.TryResize(buses); !resized) {
            return resized;
        }

        if (auto resized = plan.format.TryResize(buses); !resized) {
            return resized;
        }
    }

    // 버스 입력과 dry 사본은 앰비소닉 버스(FOA 4채널 — 3.55.3절)도 담는다.
    const uint32 busChannels = outputs > FoaChannelCount ? outputs : FoaChannelCount;
    for (uint32 bus = MasterBusIndex + 1; bus < buses; ++bus) {
        auto created = PlanarBuffer::TryCreate(busChannels, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        busInputs_[bus] = Move(created.Value());
    }

    PlanarBuffer* const scratches[] = {&prePan_, &postPan_, &sendScratch_, &dryScratch_};
    for (PlanarBuffer* scratch : scratches) {
        auto created = PlanarBuffer::TryCreate(busChannels, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        *scratch = Move(created.Value());
    }

    auto pre = PlanarBuffer::TryCreate(MaxClipChannels, frames, allocator);
    if (!pre) {
        return Result<void>::Failure(pre.Error());
    }

    auto curve = PlanarBuffer::TryCreate(1, frames, allocator);
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    preScratch_ = Move(pre.Value());
    masterGainCurve_ = Move(curve.Value());
    if (auto signal = InitializeSignalBuses(allocator, frames); !signal) {
        return signal;
    }

    // Master 칸과 처음 plan(Master 하나)이다. RT는 처음부터 이 plan을 채택한 상태다.
    controlBuses_[MasterBusIndex].generation = MasterBusGeneration;
    controlBuses_[MasterBusIndex].acquired = true;
    controlBuses_[MasterBusIndex].inLatestPlan = true;
    BusPlan& initial = plans_[0];
    initial.serial = InitialPlanSerial;
    initial.generation[MasterBusIndex] = MasterBusGeneration;
    initial.order[0] = MasterBusIndex;
    initial.orderCount = 1;
    rtBuses_[MasterBusIndex].generation = MasterBusGeneration;
    planWord_ = InitialPlanSerial << PlanWordBufferBits;
    adoptedPlanSerial_ = InitialPlanSerial;
    publishedPlanSerial_ = InitialPlanSerial;
    counters_.activeBuses = 1;
    return Result<void>::Success();
}

// --- 제어 쪽: clip 테이블 ---

Result<AudioClipId> AudioMixer::RegisterClip(const AudioClipDesc& desc) noexcept {
    if (!IsSupportedClipChannelCount(desc.channelCount) || desc.frameCount == 0 ||
        desc.sampleRate < MinClipSampleRate || desc.sampleRate > MaxClipSampleRate) {
        return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
    }

    const bool wholeLoop = desc.loopBegin == 0 && desc.loopEnd == 0;
    if (!wholeLoop && !(desc.loopBegin < desc.loopEnd && desc.loopEnd <= desc.frameCount)) {
        return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
    }

    // NaN 하나가 필터 상태를 영구 NaN으로 만들고 마스터 합 전체를 지우므로 등록 때 거른다.
    for (uint32 channel = 0; channel < desc.channelCount; ++channel) {
        const float* samples = desc.channels[channel];
        if (samples == nullptr) {
            return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 frame = 0; frame < desc.frameCount; ++frame) {
            if (!math::IsFinite(samples[frame])) {
                return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (uint32 index = 0; index < clips_.Size(); ++index) {
        ClipSlot& slot = clips_[index];
        if (!slot.registered) {
            slot.desc = desc;
            slot.registered = true;
            slot.users = 0;
            return Result<AudioClipId>::Success(AudioClipId{index, slot.generation});
        }
    }

    return Result<AudioClipId>::Failure(ErrorCode::CapacityExceeded);
}

Result<AudioClipId> AudioMixer::RegisterStreamClip(const AudioStreamClipDesc& desc) noexcept {
    if (desc.ring == nullptr || !IsSupportedClipChannelCount(desc.channelCount) ||
        desc.channelCount > MaxStreamChannels || desc.ring->ChannelCount() != desc.channelCount ||
        desc.frameCount == 0 || desc.sampleRate < MinClipSampleRate ||
        desc.sampleRate > MaxClipSampleRate) {
        return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
    }

    AudioClipDesc clip;
    clip.channelCount = desc.channelCount;
    clip.frameCount = desc.frameCount;
    clip.sampleRate = desc.sampleRate;
    clip.loopBegin = desc.loopBegin;
    clip.loopEnd = desc.loopEnd;
    const bool wholeLoop = clip.loopBegin == 0 && clip.loopEnd == 0;
    if (!wholeLoop && !(clip.loopBegin < clip.loopEnd && clip.loopEnd <= clip.frameCount)) {
        return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    LoopRange(clip, loopBegin, loopEnd);
    if (desc.startFrame >= clip.frameCount || (desc.loop && desc.startFrame >= loopEnd)) {
        return Result<AudioClipId>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < clips_.Size(); ++index) {
        ClipSlot& slot = clips_[index];
        if (!slot.registered) {
            slot.desc = clip;
            slot.registered = true;
            slot.users = 0;
            slot.stream = desc.ring;
            slot.streamStartFrame = desc.startFrame;
            slot.streamLoop = desc.loop;
            slot.streamSkip = desc.skipStarvation;
            slot.streamStartNow = desc.startNow;
            return Result<AudioClipId>::Success(AudioClipId{index, slot.generation});
        }
    }

    return Result<AudioClipId>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> AudioMixer::UnregisterClip(AudioClipId clip) noexcept {
    if (clip.index >= clips_.Size() || !clips_[clip.index].registered ||
        clips_[clip.index].generation != clip.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ClipSlot& slot = clips_[clip.index];
    if (slot.generator != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (slot.users > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    slot.registered = false;
    slot.desc = AudioClipDesc{};
    slot.stream = nullptr;
    slot.streamStartFrame = 0;
    slot.streamLoop = false;
    slot.streamSkip = false;
    slot.streamStartNow = false;
    slot.signal = false;
    slot.signalLoop = false;
    slot.signalBus = AudioSignalBusHandle{};
    slot.signalBusChannels = 0;
    slot.generation = NextGeneration(slot.generation);
    return Result<void>::Success();
}

Result<AudioClipId> AudioMixer::RegisterGenerator(UniquePtr<AudioGenerator> generator,
                                                  Allocator& allocator) noexcept {
    using Registered = Result<AudioClipId>;
    if (!generator || !IsSupportedClipChannelCount(generator->Channels()) ||
        generator->SampleRate() < MinClipSampleRate ||
        generator->SampleRate() > MaxClipSampleRate) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < clips_.Size(); ++index) {
        ClipSlot& slot = clips_[index];
        if (slot.registered) {
            continue;
        }

        auto fifo = PlanarBuffer::TryCreate(generator->Channels(), GeneratorFifoFrames, allocator);
        if (!fifo) {
            return Registered::Failure(fifo.Error());
        }

        // 원본 길이를 모른다: desc는 1 frame non-loop로 두고 끝은 RT가 generatorEnd로 정한다.
        slot.desc = AudioClipDesc{};
        slot.desc.channelCount = generator->Channels();
        slot.desc.frameCount = 1;
        slot.desc.sampleRate = generator->SampleRate();
        slot.generator = generator.Get();
        slot.fifoStart = 0;
        slot.fifoCount = 0;
        slot.generatorEnd = NoGeneratorEndFrame;
        slot.generatorPlayed = false;
        slot.registered = true;
        slot.users = 0;
        generatorFifos_[index] = Move(fifo.Value());
        generatorOwners_[index] = Move(generator);
        return Registered::Success(AudioClipId{index, slot.generation});
    }

    return Registered::Failure(ErrorCode::CapacityExceeded);
}

Result<UniquePtr<AudioGenerator>> AudioMixer::UnregisterGenerator(AudioClipId clip) noexcept {
    using Released = Result<UniquePtr<AudioGenerator>>;
    if (clip.index >= clips_.Size() || !clips_[clip.index].registered ||
        clips_[clip.index].generation != clip.generation) {
        return Released::Failure(ErrorCode::StaleHandle);
    }

    ClipSlot& slot = clips_[clip.index];
    if (slot.generator == nullptr) {
        return Released::Failure(ErrorCode::InvalidArgument);
    }

    if (slot.users > 0) {
        return Released::Failure(ErrorCode::Busy);
    }

    UniquePtr<AudioGenerator> owned = Move(generatorOwners_[clip.index]);
    generatorFifos_[clip.index] = PlanarBuffer{};
    const uint32 generation = NextGeneration(slot.generation);
    slot = ClipSlot{};
    slot.generation = generation;
    return Released::Success(Move(owned));
}

void AudioMixer::ReleaseGenerators() noexcept {
    for (usize index = 0; index < clips_.Size(); ++index) {
        ClipSlot& slot = clips_[index];
        if (slot.generator == nullptr) {
            continue;
        }

        generatorOwners_[index].Reset();
        generatorFifos_[index] = PlanarBuffer{};
        const uint32 generation = NextGeneration(slot.generation);
        slot = ClipSlot{};
        slot.generation = generation;
    }
}

// --- 제어 쪽: voice ---

AudioMixer::ControlVoice* AudioMixer::FindControl(AudioVoiceHandle voice) noexcept {
    if (voice.index >= controlVoices_.Size()) {
        return nullptr;
    }

    ControlVoice& slot = controlVoices_[voice.index];
    return slot.state != ControlState::Idle && slot.generation == voice.generation ? &slot
                                                                                   : nullptr;
}

const AudioMixer::ControlVoice* AudioMixer::FindControl(AudioVoiceHandle voice) const noexcept {
    if (voice.index >= controlVoices_.Size()) {
        return nullptr;
    }

    const ControlVoice& slot = controlVoices_[voice.index];
    return slot.state != ControlState::Idle && slot.generation == voice.generation ? &slot
                                                                                   : nullptr;
}

Result<void> AudioMixer::CheckCommandTarget(AudioVoiceHandle voice) const noexcept {
    const ControlVoice* slot = FindControl(voice);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // Play를 만들지 않은 voice에는 명령을 낼 수 없다(3.23.1절 — RT가 첫 명령으로 수명을 안다).
    if (slot->state == ControlState::Reserved) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<AudioVoiceHandle> AudioMixer::AcquireVoice() noexcept {
    const uint32 count = static_cast<uint32>(controlVoices_.Size());
    for (uint32 step = 0; step < count; ++step) {
        const uint32 index = (nextVoiceSearch_ + step) % count;
        ControlVoice& slot = controlVoices_[index];
        if (slot.state == ControlState::Idle) {
            slot.state = ControlState::Reserved;
            slot.releaseMixFrame = UnsetMixFrame;
            slot.requestedStopFade = NumericLimits<uint32>::Max();
            slot.requestedStopCut = false;
            nextVoiceSearch_ = (index + 1) % count;
            return Result<AudioVoiceHandle>::Success(AudioVoiceHandle{index, slot.generation});
        }
    }

    return Result<AudioVoiceHandle>::Failure(ErrorCode::CapacityExceeded);
}

Result<AudioRtCommand> AudioMixer::PreparePlay(AudioVoiceHandle voice, AudioClipId clip,
                                               uint32 startFrame, bool loop,
                                               const AudioVoiceParams& params) noexcept {
    return PreparePlay(voice, clip, startFrame, loop, params, MasterRoute());
}

Result<AudioRtCommand> AudioMixer::PreparePlay(AudioVoiceHandle voice, AudioClipId clip,
                                               uint32 startFrame, bool loop,
                                               const AudioVoiceParams& params,
                                               const AudioVoiceRoute& route) noexcept {
    return PreparePlay(voice, clip, startFrame, loop, params, route, AudioVoiceSpatialization{});
}

Result<AudioRtCommand>
AudioMixer::PreparePlay(AudioVoiceHandle voice, AudioClipId clip, uint32 startFrame, bool loop,
                        const AudioVoiceParams& params, const AudioVoiceRoute& route,
                        const AudioVoiceSpatialization& spatialization) noexcept {
    return PreparePlay(voice, clip, startFrame, loop, params, route, spatialization,
                       AudioVoiceEffects{});
}

Result<AudioRtCommand> AudioMixer::PreparePlay(AudioVoiceHandle voice, AudioClipId clip,
                                               uint32 startFrame, bool loop,
                                               const AudioVoiceParams& params,
                                               const AudioVoiceRoute& route,
                                               const AudioVoiceSpatialization& spatialization,
                                               const AudioVoiceEffects& effects) noexcept {
    ControlVoice* slot = FindControl(voice);
    if (slot == nullptr || clip.index >= clips_.Size() || !clips_[clip.index].registered ||
        clips_[clip.index].generation != clip.generation) {
        return Result<AudioRtCommand>::Failure(ErrorCode::StaleHandle);
    }

    const AudioClipDesc& desc = clips_[clip.index].desc;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    LoopRange(desc, loopBegin, loopEnd);
    // 3채널 이상 clip의 방위각 요청은 RT가 2D 채널 맵으로 바꾼다(3.50.4절 — 거부하지 않는다).
    if (slot->state != ControlState::Reserved || startFrame >= desc.frameCount ||
        (loop && startFrame >= loopEnd) || !IsValidParams(params) || !ValidateRoute(route)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    // 스트림 clip은 등록 값과 같은 시작·loop이고 voice 하나만 묶는다(SPSC 링 — 3.40.1절).
    const ClipSlot& clipSlot = clips_[clip.index];
    // 신호 버스 원본은 startFrame 0, loop = 무한이다(3.54.3절).
    if (clipSlot.signal && (startFrame != 0 || loop != clipSlot.signalLoop)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    // 생성기 원본은 startFrame 0, loop 거짓(끝은 생성기)이고 voice 하나만 묶는다(3.57.8절).
    if (clipSlot.generator != nullptr && (loop || clipSlot.users != 0)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    // plugin voice(3.55.2절): plugin이 있고 채널이 plugin 상한 이하인 PCM·스트림 원본만이다.
    if (spatialization.enabled &&
        (spatializer_ == nullptr || desc.channelCount > spatializerMaxChannels_ ||
         clipSlot.signal)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    if (clipSlot.stream != nullptr && (startFrame != clipSlot.streamStartFrame ||
                                       loop != clipSlot.streamLoop || clipSlot.users != 0)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = ValidateVoiceEffects(effects, desc.channelCount); !checked) {
        return Result<AudioRtCommand>::Failure(checked.Error());
    }

    // clip을 voice에 묶고 사용 수를 올린다. ReleaseVoice가 내린다(해제된 PCM을 읽지 않게).
    ++clips_[clip.index].users;
    slot->clipIndex = clip.index;
    slot->state = ControlState::Submitted;
    // 시작 라우팅은 Play 명령을 내기 전에 쓴다(명령 링 게시가 RT에 보이게 한다 — 3.45.5절).
    sharedVoices_[voice.index].startRoute = route;
    sharedVoices_[voice.index].startSpatialSettings =
        spatialization.enabled ? spatialization.settings : nullptr;
    sharedVoices_[voice.index].startSpatial = spatialization.initial;
    BindVoiceEffects(voice, effects);

    AudioRtCommand command;
    command.type = AudioRtCommandType::Play;
    command.voice = voice;
    command.params = params;
    command.clipIndex = clip.index;
    command.startFrame = startFrame;
    command.loop = loop;
    command.stopAllEpoch = controlStopAllEpoch_;
    command.spatialize = spatialization.enabled;
    command.sequence = ++nextSequence_;
    return Result<AudioRtCommand>::Success(command);
}

Result<void> AudioMixer::AbandonPreparedPlay(AudioVoiceHandle voice) noexcept {
    ControlVoice* slot = FindControl(voice);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (slot->state != ControlState::Submitted ||
        slot->requestedStopFade != NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ROCKS_ASSERT(clips_[slot->clipIndex].users > 0);
    --clips_[slot->clipIndex].users;
    UnbindVoiceEffects(*slot);
    slot->state = ControlState::Reserved;
    return Result<void>::Success();
}

Result<AudioRtCommand> AudioMixer::MakeStop(AudioVoiceHandle voice, uint64 mixFrame,
                                            uint32 fadeFrames, AudioStopTail tail) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return Result<AudioRtCommand>::Failure(checked.Error());
    }

    AudioRtCommand command;
    command.type = AudioRtCommandType::Stop;
    command.voice = voice;
    command.mixFrame = mixFrame;
    command.fadeFrames = fadeFrames;
    command.stopTail = tail;
    command.sequence = ++nextSequence_;
    return Result<AudioRtCommand>::Success(command);
}

Result<AudioRtCommand> AudioMixer::MakeSetParams(AudioVoiceHandle voice, uint64 mixFrame,
                                                 const AudioVoiceParams& params,
                                                 uint32 rampFrames) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return Result<AudioRtCommand>::Failure(checked.Error());
    }

    if (!IsValidParams(params)) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    AudioRtCommand command;
    command.type = AudioRtCommandType::SetParams;
    command.voice = voice;
    command.mixFrame = mixFrame;
    command.params = params;
    command.rampFrames = rampFrames;
    command.sequence = ++nextSequence_;
    return Result<AudioRtCommand>::Success(command);
}

Result<AudioRtCommand> AudioMixer::MakeSetMasterGain(uint64 mixFrame, float gain,
                                                     uint32 rampFrames) noexcept {
    if (!math::IsFinite(gain) || gain < 0.0f || gain > MaxMasterGain) {
        return Result<AudioRtCommand>::Failure(ErrorCode::InvalidArgument);
    }

    AudioRtCommand command;
    command.type = AudioRtCommandType::SetMasterGain;
    command.mixFrame = mixFrame;
    command.masterGain = gain;
    command.rampFrames = rampFrames;
    command.sequence = ++nextSequence_;
    return Result<AudioRtCommand>::Success(command);
}

Result<void> AudioMixer::PublishParams(AudioVoiceHandle voice,
                                       const AudioVoiceParams& params) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return checked;
    }

    if (!IsValidParams(params)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // seqlock 쓰기(3.23.2절): version을 홀수로 → release fence → 내용 → version을 짝수로(release).
    SharedVoice& shared = sharedVoices_[voice.index];
    const uint64 sequence = ++nextSequence_;
    const uint32 version = AtomicLoad<MemoryOrder::Relaxed>(&shared.version);
    AtomicStore<MemoryOrder::Relaxed>(&shared.version, version + 1);
    AtomicThreadFence<MemoryOrder::Release>();
    const uint32 words[SeqlockWords] = {
        voice.generation,
        static_cast<uint32>(sequence & LowWordMask),
        static_cast<uint32>(sequence >> HighWordShift),
        FloatBits(params.gain),
        FloatBits(params.pitch),
        static_cast<uint32>(params.panMode) |
            (static_cast<uint32>(params.omniMode) << OmniModeShift) |
            (params.paused ? 1u << PausedShift : 0u) |
            (params.centerChannelOnly ? 1u << CenterOnlyShift : 0u),
        FloatBits(params.azimuthDegrees),
        FloatBits(params.rightAzimuthDegrees),
        FloatBits(params.nonSpatializedAmount),
        FloatBits(params.lowPassCutoffHz),
        FloatBits(params.highPassCutoffHz),
        FloatBits(params.attenuationGain),
        params.rampFrames,
        FloatBits(params.elevationDegrees),
        FloatBits(params.soundfieldRotation.x),
        FloatBits(params.soundfieldRotation.y),
        FloatBits(params.soundfieldRotation.z),
        FloatBits(params.soundfieldRotation.w),
        FloatBits(params.outputGain)};
    for (uint32 word = 0; word < SeqlockWords; ++word) {
        AtomicStore<MemoryOrder::Relaxed>(&shared.contents[word], words[word]);
    }

    AtomicStore<MemoryOrder::Release>(&shared.version, version + 2);
    return Result<void>::Success();
}

Result<void> AudioMixer::RequestStop(AudioVoiceHandle voice, uint32 fadeFrames,
                                     AudioStopTail tail) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return checked;
    }

    // mailbox에는 이 수명에서 낸 fade의 최소값만 쓴다. 값이 줄기만 하므로 RT가 언제 읽어도 가장
    // 이른 끝을 보고, 같은 값이 되돌아오는 ABA도 없다(3.23.3절). 꼬리를 자르라는 표시도 켜지기만
    // 한다(3.72.2절).
    ControlVoice& control = controlVoices_[voice.index];
    fadeFrames = fadeFrames < MaxStopFadeFrames ? fadeFrames : MaxStopFadeFrames;
    // 꼬리만 나는 voice의 정지는 꼬리를 줄여 끝낸다.
    const bool tailing = AtomicLoad<MemoryOrder::Acquire>(
                             &sharedVoices_[voice.index].sourceEndedGeneration) == voice.generation;
    const bool cut = control.requestedStopCut || tail == AudioStopTail::Cut || tailing;
    const bool firstCut = cut && !control.requestedStopCut;
    // 꼬리를 남긴 정지의 fade는 원본의 것이라, 처음 자르는 정지는 자기 fade를 쓴다(합치면 나던
    // 꼬리가 뚝 끊긴다).
    const bool replaces = firstCut && control.playsTail;
    if (!firstCut && fadeFrames >= control.requestedStopFade) {
        return Result<void>::Success();
    }

    if (replaces || fadeFrames < control.requestedStopFade) {
        control.requestedStopFade = fadeFrames;
    }

    control.requestedStopCut = cut;
    const uint64 value = (static_cast<uint64>(voice.generation) << HighWordShift) |
                         (cut ? StopCutBit : 0u) | control.requestedStopFade;
    AtomicStore<MemoryOrder::Release>(&sharedVoices_[voice.index].mailbox, value);
    return Result<void>::Success();
}

void AudioMixer::StopAll(uint32 fadeFrames) noexcept {
    // RT가 아직 이전 epoch를 처리하지 않았으면 그 fade와 새 fade 중 짧은 쪽을 낸다(마지막 쓰기가
    // 앞선 StopAll(0)을 지우지 않게 — 3.23.4절).
    if (AtomicLoad<MemoryOrder::Acquire>(&publishedStopAllEpoch_) != controlStopAllEpoch_ &&
        controlStopAllFade_ < fadeFrames) {
        fadeFrames = controlStopAllFade_;
    }

    controlStopAllFade_ = fadeFrames;
    ++controlStopAllEpoch_;
    const uint64 value = (static_cast<uint64>(controlStopAllEpoch_) << HighWordShift) | fadeFrames;
    AtomicStore<MemoryOrder::Release>(&stopAllWord_, value);
}

bool AudioMixer::ReadTerminal(uint32 index, uint32 generation, AudioVoiceTerminal& terminal,
                              uint64& releaseMixFrame) const noexcept {
    const SharedVoice& shared = sharedVoices_[index];
    const uint64 word = AtomicLoad<MemoryOrder::Acquire>(&shared.terminal);
    if (word == 0 || static_cast<uint32>(word >> HighWordShift) != generation) {
        return false;
    }

    terminal.voice = AudioVoiceHandle{index, generation};
    terminal.reason = static_cast<AudioVoiceEndReason>(word & ReasonMask);
    terminal.endMixFrame = AtomicLoad<MemoryOrder::Relaxed>(&shared.endMixFrame);
    releaseMixFrame = AtomicLoad<MemoryOrder::Relaxed>(&shared.releaseMixFrame);
    return true;
}

Result<void> AudioMixer::ReleaseVoice(AudioVoiceHandle voice) noexcept {
    ControlVoice* slot = FindControl(voice);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (slot->state == ControlState::Finished && CompletedMixFrame() >= slot->releaseMixFrame) {
        ROCKS_ASSERT(clips_[slot->clipIndex].users > 0);
        --clips_[slot->clipIndex].users;
        UnbindVoiceEffects(*slot);
    } else if (slot->state != ControlState::Reserved) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    slot->state = ControlState::Idle;
    slot->generation = NextGeneration(slot->generation);
    return Result<void>::Success();
}

Result<AudioVoiceStatus> AudioMixer::QueryVoice(AudioVoiceHandle voice) const noexcept {
    const ControlVoice* slot = FindControl(voice);
    if (slot == nullptr) {
        return Result<AudioVoiceStatus>::Failure(ErrorCode::StaleHandle);
    }

    AudioVoiceStatus status;
    if (slot->state == ControlState::Reserved) {
        status.state = AudioVoiceState::Reserved;
        return Result<AudioVoiceStatus>::Success(status);
    }

    // 읽기 순서: terminal → start(3.23.5절).
    AudioVoiceTerminal terminal;
    uint64 releaseMixFrame = UnsetMixFrame;
    const bool finished = ReadTerminal(voice.index, voice.generation, terminal, releaseMixFrame);
    const SharedVoice& shared = sharedVoices_[voice.index];
    const bool started =
        AtomicLoad<MemoryOrder::Acquire>(&shared.startGeneration) == voice.generation;
    if (started) {
        status.startMixFrame = AtomicLoad<MemoryOrder::Relaxed>(&shared.startMixFrame);
    }

    if (finished) {
        status.state = AudioVoiceState::Finished;
        status.endReason = terminal.reason;
        status.endMixFrame = terminal.endMixFrame;
        status.releaseMixFrame = releaseMixFrame;
    } else {
        status.state = started ? AudioVoiceState::Playing : AudioVoiceState::Prepared;
    }

    status.sourceEnded = !finished && AtomicLoad<MemoryOrder::Acquire>(
                                          &shared.sourceEndedGeneration) == voice.generation;

    ReadUnread(voice.index, voice.generation, status);
    return Result<AudioVoiceStatus>::Success(status);
}

void AudioMixer::ReadUnread(uint32 index, uint32 generation,
                            AudioVoiceStatus& status) const noexcept {
    // seqlock 읽기(3.44.5절): version(acquire) → 내용(relaxed) → acquire fence → version 재확인.
    const SharedVoice& shared = sharedVoices_[index];
    for (uint32 attempt = 0; attempt < MaxUnreadReadAttempts; ++attempt) {
        const uint32 before = AtomicLoad<MemoryOrder::Acquire>(&shared.unreadVersion);
        if ((before & SeqlockWritingBit) != 0) {
            continue;
        }

        const uint32 owner = AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadGeneration);
        const uint32 paused = AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadPaused);
        const uint64 frames = AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadFrames);
        const uint64 asOf = AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadAsOfFrame);
        AtomicThreadFence<MemoryOrder::Acquire>();
        if (AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadVersion) != before) {
            continue;
        }

        if (before != 0 && owner == generation) {
            status.unreadFrames = frames;
            status.unreadAsOfFrame = asOf;
            status.pausedAtAsOf = paused != 0;
        }

        return;
    }

    status.unreadReadFailed = true;
}

uint32 AudioMixer::CollectFinished(Span<AudioVoiceTerminal> out) noexcept {
    uint32 written = 0;
    for (uint32 index = 0; index < controlVoices_.Size() && written < out.Size(); ++index) {
        ControlVoice& slot = controlVoices_[index];
        if (slot.state != ControlState::Submitted) {
            continue;
        }

        uint64 releaseMixFrame = UnsetMixFrame;
        if (ReadTerminal(index, slot.generation, out[written], releaseMixFrame)) {
            slot.state = ControlState::Finished;
            slot.releaseMixFrame = releaseMixFrame;
            ++written;
        }
    }

    return written;
}

uint64 AudioMixer::CompletedMixFrame() const noexcept {
    return AtomicLoad<MemoryOrder::Acquire>(&completedMixFrame_);
}

AudioMixerCounters AudioMixer::CountersSnapshot() const noexcept {
    uint64 words[CounterSnapshotWords] = {};
    for (uint32 index = 0; index < CounterSnapshotWords; ++index) {
        words[index] = AtomicLoad<MemoryOrder::Relaxed>(&counterSnapshot_[index]);
    }

    AudioMixerCounters counters;
    uint32 next = 0;
    counters.lateCommands = words[next++];
    counters.lateFrames = words[next++];
    counters.deferredCommands = words[next++];
    counters.staleCommands = words[next++];
    for (uint64& ignored : counters.ignoredCommands) {
        ignored = words[next++];
    }

    counters.clampedParams = words[next++];
    counters.nonFiniteSamples = words[next++];
    counters.clippedSamples = words[next++];
    counters.skippedSeqlockReads = words[next++];
    counters.streamStarvedFrames = words[next++];
    counters.streamStartDelayFrames = words[next++];
    counters.streamSkippedFrames = words[next++];
    counters.pausedVoices = words[next++];
    counters.staleBusSends = words[next++];
    counters.staleSignalBusUses = words[next++];
    counters.cutBusSends = words[next++];
    counters.activeBuses = words[next++];
    counters.effectsProcessed = words[next++];
    counters.disabledBuses = words[next++];
    counters.activeEffects = words[next++];
    counters.spatializerVoices = words[next++];
    counters.ambisonicVoices = words[next++];
    counters.ambisonicBuses = words[next++];
    counters.spatialParamsStale = words[next++];
    counters.effectResets = words[next++];
    return counters;
}

// --- RT 쪽: 경계 값 처리 ---

void AudioMixer::AdoptLifetime(VoiceSlot& slot, uint32 generation) noexcept {
    slot.generation = generation;
    slot.state = AudioVoiceState::Prepared;
    slot.hasPendingParams = false;
    slot.pendingParamsSequence = 0;
    slot.lastAppliedSequence = 0;
    slot.stopReason = AudioVoiceEndReason::Stopped;
    slot.awaitingStream = false;
    slot.startDeferred = false;
    slot.skipDebt = 0.0;
    slot.skipUntilFed = false;
    slot.pauseState = PauseState::Running;
    slot.pauseGain.Reset(1.0f);
    slot.unreadFrames = 0;
    slot.unreadDirty = false;
    slot.effects.bound.count = 0;
    slot.effects.cutStop = false;
    slot.effects.sourceEnded = false;
}

void AudioMixer::Finish(uint32 index, VoiceSlot& slot, AudioVoiceEndReason reason,
                        uint64 frame) noexcept {
    slot.state = AudioVoiceState::Finished;
    ReleaseSpatializer(index, slot);
    // 두 frame을 쓴 뒤 word를 출판한다. 이 뒤로 RT는 그 수명의 clip·PCM·DSP를 읽지 않는다.
    SharedVoice& shared = sharedVoices_[index];
    AtomicStore<MemoryOrder::Relaxed>(&shared.endMixFrame, frame);
    AtomicStore<MemoryOrder::Relaxed>(&shared.releaseMixFrame, mixFrame_ + config_.blockFrames);
    const uint64 word =
        (static_cast<uint64>(slot.generation) << HighWordShift) | static_cast<uint64>(reason);
    AtomicStore<MemoryOrder::Release>(&shared.terminal, word);
}

void AudioMixer::ApplyStop(uint32 index, VoiceSlot& slot, uint32 fadeFrames, AudioStopTail tail,
                           uint64 frame, AudioVoiceEndReason reason, bool countIgnored) noexcept {
    // 꼬리를 남기는 정지는 fade가 0이어도 원본만 바로 끝낸다(3.72.2절). 원본이 이미 끝났으면 끝난
    // 까닭은 그때 것이다.
    const bool hasEffects = slot.effects.bound.count != 0;
    const bool keepsTail = hasEffects && KeepsTail(slot.effects, tail);
    if (slot.effects.sourceEnded) {
        reason = slot.effects.endReason;
    }

    switch (slot.state) {
    case AudioVoiceState::Prepared:
        // 시작 전 Stop은 fade 없이 바로 끝낸다(UE StopInternal). 뒤에 오는 Play는 무시된다.
        Finish(index, slot, reason, frame);
        return;
    case AudioVoiceState::Playing:
        // 시작 수위를 기다리는 스트림 voice와 일시정지로 시작을 미룬 voice는 낸 소리가 없으므로
        // 바로 끝낸다(3.40.1·3.44.5절).
        if ((fadeFrames == 0 && !keepsTail) || slot.awaitingStream || slot.startDeferred) {
            Finish(index, slot, reason, frame);
        } else if (hasEffects) {
            StopVoiceEffects(slot, fadeFrames, tail, reason);
        } else {
            slot.state = AudioVoiceState::Stopping;
            slot.stopReason = reason;
            slot.fade.SetTarget(0.0f, fadeFrames);
        }

        return;
    case AudioVoiceState::Stopping:
        // 반복 Stop은 남은 fade보다 일찍 끝날 때만 받아들인다(steal의 fade 0 포함).
        if (fadeFrames == 0 && !keepsTail) {
            Finish(index, slot, reason, frame);
            return;
        }

        if (hasEffects) {
            if (StopVoiceEffects(slot, fadeFrames, tail, reason)) {
                return;
            }

            break;
        }

        if (fadeFrames < slot.fade.RemainingFrames()) {
            slot.stopReason = reason;
            slot.fade.SetTarget(0.0f, fadeFrames);
            return;
        }

        break;
    case AudioVoiceState::Idle:
    case AudioVoiceState::Reserved:
    case AudioVoiceState::Finished:
        break;
    }

    // stop-all이 건너뛴 voice는 명령 무시가 아니므로 세지 않는다.
    if (countIgnored) {
        ++counters_.ignoredCommands[static_cast<uint32>(AudioRtCommandType::Stop)];
    }
}

void AudioMixer::ProcessStopAll(uint64 frame) noexcept {
    const uint64 word = AtomicLoad<MemoryOrder::Acquire>(&stopAllWord_);
    const uint32 epoch = static_cast<uint32>(word >> HighWordShift);
    if (epoch == processedStopAllEpoch_) {
        return;
    }

    processedStopAllEpoch_ = epoch;
    AtomicStore<MemoryOrder::Release>(&publishedStopAllEpoch_, epoch);
    const uint32 fadeFrames = static_cast<uint32>(word & LowWordMask);
    for (uint32 index = 0; index < voices_.Size(); ++index) {
        VoiceSlot& slot = voices_[index];
        if (slot.state == AudioVoiceState::Prepared || slot.state == AudioVoiceState::Playing ||
            slot.state == AudioVoiceState::Stopping) {
            ApplyStop(index, slot, fadeFrames, AudioStopTail::Cut, frame,
                      AudioVoiceEndReason::StoppedAll, false);
        }
    }
}

void AudioMixer::ProcessMailboxes(uint64 frame) noexcept {
    for (uint32 index = 0; index < voices_.Size(); ++index) {
        VoiceSlot& slot = voices_[index];
        const uint64 value = AtomicLoad<MemoryOrder::Acquire>(&sharedVoices_[index].mailbox);
        if (value == 0 || value == slot.lastMailbox) {
            continue;
        }

        slot.lastMailbox = value;
        const uint32 generation = static_cast<uint32>(value >> HighWordShift);
        const int32 delta = GenerationDelta(generation, slot.generation);
        if (delta < 0) {
            ++counters_.staleCommands;
            continue;
        }

        // Play가 아직 대기 중인데 stop이 먼저 보이면 새 수명을 Prepared로 열고 바로 끝낸다.
        if (delta > 0) {
            AdoptLifetime(slot, generation);
        }

        const uint32 word = static_cast<uint32>(value & LowWordMask);
        ApplyStop(index, slot, word & MaxStopFadeFrames,
                  (word & StopCutBit) != 0 ? AudioStopTail::Cut : AudioStopTail::Play, frame,
                  AudioVoiceEndReason::Stopped, true);
    }
}

bool AudioMixer::ReadSeqlock(uint32 index, uint32& generation, uint64& sequence,
                             AudioVoiceParams& params) noexcept {
    static_assert(SeqlockWords == SeqlockWordCount,
                  "Seqlock contents must match the SeqlockWord layout");
    static_assert(CounterSnapshotWords * sizeof(uint64) == sizeof(AudioMixerCounters),
                  "Counter snapshot must cover every AudioMixerCounters field");
    // seqlock 읽기(3.23.2절): version(acquire) → 내용(relaxed) → acquire fence → version 재확인.
    // 홀수·불일치면 건너뛰고 재시도하지 않는다(대기 금지).
    const SharedVoice& shared = sharedVoices_[index];
    const uint32 before = AtomicLoad<MemoryOrder::Acquire>(&shared.version);
    if ((before & SeqlockWritingBit) != 0) {
        ++counters_.skippedSeqlockReads;
        return false;
    }

    if (before == 0) {
        return false;
    }

    uint32 words[SeqlockWords] = {};
    for (uint32 word = 0; word < SeqlockWords; ++word) {
        words[word] = AtomicLoad<MemoryOrder::Relaxed>(&shared.contents[word]);
    }

    if (seqlockReadHook_ != nullptr) {
        seqlockReadHook_(*this, index);
    }

    AtomicThreadFence<MemoryOrder::Acquire>();
    const uint32 after = AtomicLoad<MemoryOrder::Relaxed>(&shared.version);
    if (before != after) {
        ++counters_.skippedSeqlockReads;
        return false;
    }

    generation = words[SeqlockGeneration];
    sequence = (static_cast<uint64>(words[SeqlockSequenceHigh]) << HighWordShift) |
               words[SeqlockSequenceLow];
    params.gain = BitsFloat(words[SeqlockGain]);
    params.pitch = BitsFloat(words[SeqlockPitch]);
    params.panMode = static_cast<AudioPanMode>(words[SeqlockPanMode] & PanModeMask);
    params.omniMode =
        static_cast<AudioOmniMode>((words[SeqlockPanMode] >> OmniModeShift) & OmniModeMask);
    params.azimuthDegrees = BitsFloat(words[SeqlockAzimuth]);
    params.rightAzimuthDegrees = BitsFloat(words[SeqlockRightAzimuth]);
    params.nonSpatializedAmount = BitsFloat(words[SeqlockNonSpatialized]);
    params.lowPassCutoffHz = BitsFloat(words[SeqlockLowPass]);
    params.highPassCutoffHz = BitsFloat(words[SeqlockHighPass]);
    params.attenuationGain = BitsFloat(words[SeqlockAttenuation]);
    params.outputGain = BitsFloat(words[SeqlockOutputGain]);
    params.rampFrames = words[SeqlockRampFrames];
    params.elevationDegrees = BitsFloat(words[SeqlockElevation]);
    params.soundfieldRotation =
        Quat(BitsFloat(words[SeqlockRotationX]), BitsFloat(words[SeqlockRotationY]),
             BitsFloat(words[SeqlockRotationZ]), BitsFloat(words[SeqlockRotationW]));
    params.paused = ((words[SeqlockPanMode] >> PausedShift) & 1u) != 0;
    params.centerChannelOnly = ((words[SeqlockPanMode] >> CenterOnlyShift) & 1u) != 0;
    return true;
}

void AudioMixer::ApplySeqlock(uint32 index, VoiceSlot& slot, bool immediate) noexcept {
    uint32 generation = 0;
    uint64 sequence = 0;
    AudioVoiceParams params;
    if (!ReadSeqlock(index, generation, sequence, params) || generation != slot.generation ||
        sequence <= slot.lastAppliedSequence) {
        return;
    }

    slot.lastAppliedSequence = sequence;
    if (slot.state == AudioVoiceState::Prepared) {
        if (!slot.hasPendingParams || sequence > slot.pendingParamsSequence) {
            slot.params = params;
            slot.pendingParamsSequence = sequence;
            slot.hasPendingParams = true;
        }

        return;
    }

    // 게시 값이 ramp 길이를 실으면 그 길이로 옮긴다(모듈레이션 묶음 간격 — 3.53.5절).
    const uint32 ramp =
        params.rampFrames == 0
            ? DefaultParamRampFrames
            : (params.rampFrames < MaxParamRampFrames ? params.rampFrames : MaxParamRampFrames);
    ApplyParams(slot, params, immediate ? 0u : ramp, immediate);
}

void AudioMixer::ProcessSeqlocks() noexcept {
    for (uint32 index = 0; index < voices_.Size(); ++index) {
        VoiceSlot& slot = voices_[index];
        if (slot.state == AudioVoiceState::Prepared || slot.state == AudioVoiceState::Playing ||
            slot.state == AudioVoiceState::Stopping) {
            ApplySeqlock(index, slot, false);
        }

        // 시작 전 라우팅은 StartVoice가 순번으로 고른다(3.45.5절).
        if (slot.state == AudioVoiceState::Playing || slot.state == AudioVoiceState::Stopping) {
            ApplyRouteSeqlock(index, slot);
            if (slot.spatialized) {
                ApplySpatialSeqlock(index, slot);
            }
        }
    }
}

// --- RT 쪽: 명령 ---

void AudioMixer::ApplyParams(VoiceSlot& slot, const AudioVoiceParams& requested, uint32 rampFrames,
                             bool immediate) noexcept {
    const AudioClipDesc& desc = clips_[slot.clipIndex].desc;
    uint64& clamped = counters_.clampedParams;
    AudioVoiceParams params = requested;
    const AudioVoiceParams defaults;
    params.gain = ClampCounted(params.gain, 0.0f, MaxVoiceGain, defaults.gain, clamped);
    params.pitch = ClampCounted(params.pitch, MinPitch, MaxPitch, defaults.pitch, clamped);
    params.azimuthDegrees =
        ClampCounted(params.azimuthDegrees, -NumericLimits<float>::Max(),
                     NumericLimits<float>::Max(), defaults.azimuthDegrees, clamped);
    params.rightAzimuthDegrees =
        ClampCounted(params.rightAzimuthDegrees, -NumericLimits<float>::Max(),
                     NumericLimits<float>::Max(), defaults.rightAzimuthDegrees, clamped);
    if (static_cast<uint32>(params.omniMode) >= AudioOmniModeCount) {
        ++clamped;
        params.omniMode = defaults.omniMode;
    }
    params.nonSpatializedAmount = ClampCounted(params.nonSpatializedAmount, 0.0f, 1.0f,
                                               defaults.nonSpatializedAmount, clamped);
    params.lowPassCutoffHz = ClampCounted(params.lowPassCutoffHz, 0.0f, NumericLimits<float>::Max(),
                                          defaults.lowPassCutoffHz, clamped);
    params.highPassCutoffHz =
        ClampCounted(params.highPassCutoffHz, 0.0f, NumericLimits<float>::Max(),
                     defaults.highPassCutoffHz, clamped);
    params.attenuationGain = ClampCounted(params.attenuationGain, 0.0f, MaxAttenuationGain,
                                          defaults.attenuationGain, clamped);
    params.outputGain =
        ClampCounted(params.outputGain, 0.0f, MaxVoiceGain, defaults.outputGain, clamped);
    params.elevationDegrees =
        ClampCounted(params.elevationDegrees, -NumericLimits<float>::Max(),
                     NumericLimits<float>::Max(), defaults.elevationDegrees, clamped);
    if (auto unit = params.soundfieldRotation.TryNormalize(); unit) {
        params.soundfieldRotation = unit.Value();
    } else {
        ++clamped;
        params.soundfieldRotation = Quat::Identity();
    }

    if (static_cast<uint32>(params.panMode) > static_cast<uint32>(AudioPanMode::Soundfield) ||
        (params.panMode == AudioPanMode::Azimuth && desc.channelCount > MaxAzimuthSourceChannels) ||
        (params.panMode == AudioPanMode::Soundfield && desc.channelCount != FoaChannelCount)) {
        // 방위각 패닝은 mono·stereo clip만이다(3.42.6절). 넓은 clip은 2D 채널 맵으로 바꾼다(UE
        // IsUsing3DPanning — 3.50.4절). Soundfield는 4채널 clip만이다(3.55.3절).
        ++clamped;
        params.panMode = AudioPanMode::Direct;
    }

    // external send plugin voice의 출력·send 소스는 2D 채널 맵이다(UE Is3D 거짓 — 3.55.2절).
    const AudioPanMode panMode =
        slot.spatialized && spatializerExternal_ ? AudioPanMode::Direct : params.panMode;

    const uint32 ramp =
        immediate ? 0u : (rampFrames < MaxRatioInterpFrames ? rampFrames : MaxRatioInterpFrames);
    // 효과가 없으면 효과 뒤 이득도 gain에 곱한다(3.72.2절).
    const float gain =
        slot.effects.bound.count != 0 ? params.gain : params.gain * params.outputGain;
    if (immediate) {
        slot.gain.Reset(gain);
        slot.effects.outputGain.Reset(params.outputGain);
        slot.attenuation.Reset(params.attenuationGain);
    } else {
        slot.gain.SetTarget(gain, ramp);
        slot.effects.outputGain.SetTarget(params.outputGain, ramp);
        slot.attenuation.SetTarget(params.attenuationGain, ramp);
    }

    double ratio = static_cast<double>(params.pitch) * static_cast<double>(desc.sampleRate) /
                   static_cast<double>(config_.sampleRate);
    if (ratio < MinFrameRatio || ratio > MaxFrameRatio) {
        ++clamped;
        ratio = math::Clamp(ratio, MinFrameRatio, MaxFrameRatio);
    }

    // 값은 위에서 범위 안으로 맞췄으므로 실패하지 않는다.
    const bool ratioSet = static_cast<bool>(slot.resampler.SetFrameRatio(ratio, ramp));
    const bool lowSet = static_cast<bool>(slot.lowPass.SetCutoff(params.lowPassCutoffHz, ramp));
    const bool highSet = static_cast<bool>(slot.highPass.SetCutoff(params.highPassCutoffHz, ramp));
    ROCKS_ASSERT(ratioSet && lowSet && highSet);
    (void)ratioSet;
    (void)lowSet;
    (void)highSet;

    // [원본 채널][출력 채널] 목표 이득이다.
    float targets[MaxClipChannels][MaxOutputChannels] = {};
    const uint32 outputs = OutputChannelCount();
    if (panMode == AudioPanMode::Soundfield) {
        // FOA 소스의 가상 decode(3.55.3절). 회전은 위에서 정규화했다.
        FoaDecodeMatrix decode;
        const bool decoded =
            ComputeFoaDecodeGains(params.soundfieldRotation, config_.layout, decode).IsOk();
        ROCKS_ASSERT(decoded);
        (void)decoded;
        for (uint32 source = 0; source < FoaChannelCount; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                targets[source][output] = decode.gains[source][output];
            }
        }
    } else if (panMode == AudioPanMode::Azimuth) {
        // 원본 채널마다 제 방위각과 omni 행으로 출력 행을 만든다(stereo는 L·R — 3.42.6절).
        for (uint32 source = 0; source < desc.channelCount; ++source) {
            float omni[MaxOutputChannels] = {};
            const bool omniComputed =
                ComputeOmniGains(config_.layout, params.omniMode, source, desc.channelCount,
                                 Span<float>(omni, MaxOutputChannels))
                    .IsOk();
            const float azimuth = source == 0 ? params.azimuthDegrees : params.rightAzimuthDegrees;
            const bool computed =
                omniComputed &&
                ComputeChannelGains(config_.layout, azimuth, params.nonSpatializedAmount, 0.0f,
                                    Span<const float>(omni, outputs),
                                    Span<float>(targets[source], MaxOutputChannels))
                    .IsOk();
            ROCKS_ASSERT(computed);
            (void)computed;
        }
    } else {
        // 2D 채널 맵(UE Create2DChannelMap — 3.50.4절). clip 등록이 채널 수를 검사했다.
        ChannelMapMatrix map;
        const bool made =
            Make2DChannelMap(desc.channelCount, config_.layout, params.centerChannelOnly, map)
                .IsOk();
        ROCKS_ASSERT(made);
        (void)made;
        for (uint32 source = 0; source < desc.channelCount; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                targets[source][output] = map.gains[source][output];
            }
        }
    }

    for (uint32 source = 0; source < MaxClipChannels; ++source) {
        uint8 active = 0;
        for (uint32 output = 0; output < MaxOutputChannels; ++output) {
            GainRamp& gain = slot.channelGains[source][output];
            if (immediate) {
                gain.Reset(targets[source][output]);
            } else {
                gain.SetTarget(targets[source][output], ramp);
            }

            // 0인 칸(목표와 지금 값이 모두 0)은 블록 처리에서 건너뛴다. 0으로 가는 ramp가 끝난 칸은
            // 다음 params 적용까지 계속 처리한다(값이 0이라 결과는 같고 곱셈만 남는다). 건너뛴 칸의
            // ramp는 진행하지 않지만 channelGains의 ramp 상태를 보는 곳은 없다.
            if (gain.Target() != 0.0f || gain.Current() != 0.0f) {
                active = static_cast<uint8>(active | (1u << output));
            }
        }

        slot.activeOutputs[source] = active;
    }

    // 앰비소닉 버스 인코드 이득(3.55.3절)도 같은 ramp로 옮긴다.
    float encode[MaxClipChannels][FoaChannelCount] = {};
    AudioVoiceParams effective = params;
    effective.panMode = panMode;
    ComputeEncodeTargets(effective, desc.channelCount, encode);
    for (uint32 source = 0; source < MaxClipChannels; ++source) {
        for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
            GainRamp& gain = slot.encodeGains[source][channel];
            if (immediate) {
                gain.Reset(encode[source][channel]);
            } else {
                gain.SetTarget(encode[source][channel], ramp);
            }
        }
    }

    slot.params = params;
}

void AudioMixer::StartVoice(uint32 index, VoiceSlot& slot, const AudioRtCommand& command,
                            uint64 frame) noexcept {
    slot.clipIndex = command.clipIndex;
    slot.loop = command.loop;
    const AudioClipDesc& desc = clips_[slot.clipIndex].desc;
    // Play보다 뒤 순번으로 저장된 파라미터(SetParams·seqlock)가 있으면 그것이 이긴다.
    const bool pendingWins = slot.hasPendingParams && slot.pendingParamsSequence > command.sequence;
    const AudioVoiceParams initial = pendingWins ? slot.params : command.params;
    slot.lastAppliedSequence = pendingWins ? slot.pendingParamsSequence : command.sequence;

    // DSP 상태는 clip 채널 수로 다시 만든다(할당 없음). 인자는 늘 유효하다.
    auto resampler = LinearResampler::TryCreate(desc.channelCount, 1.0);
    auto lowPass = OnePoleLowPass::TryCreate(config_.sampleRate, desc.channelCount);
    auto highPass = OnePoleHighPass::TryCreate(config_.sampleRate, desc.channelCount);
    ROCKS_ASSERT(resampler && lowPass && highPass);
    slot.resampler = resampler.Value();
    slot.lowPass = lowPass.Value();
    slot.highPass = highPass.Value();
    slot.fade.Reset(1.0f);
    slot.pauseGain.Reset(1.0f);
    slot.pauseState = PauseState::Running;
    slot.sourceCursor = command.startFrame;
    slot.skipDebt = 0.0;
    slot.skipUntilFed = clips_[slot.clipIndex].streamStartNow;
    StartVoiceEffectState(index, slot);
    // plugin voice는 패닝 전에 정한다(external이면 2D 맵 — 3.55.2절).
    StartSpatializer(index, slot, command);
    ApplyParams(slot, initial, 0, true);
    slot.hasPendingParams = false;
    slot.state = AudioVoiceState::Playing;
    // PreparePlay 뒤 Play 적용 전에 낸 출판도 바로 반영한다(3.23.2절).
    ApplySeqlock(index, slot, true);
    StartRoute(index, slot, command.sequence);
    // 일시정지된 Play는 시작을 미룬다(3.44.5절). 풀린 구간에서 RenderVoice가 시작한다.
    slot.startDeferred = slot.params.paused;
    if (!slot.startDeferred) {
        BeginPlayback(index, slot, frame);
    }
}

void AudioMixer::BeginPlayback(uint32 index, VoiceSlot& slot, uint64 frame) noexcept {
    // 스트림 원본은 시작 수위를 채운 블록에서 시작 시각을 출판한다(3.40.1절). SkipToNow는 기다리지
    // 않고 이 블록에서 시작한다(3.46.11절).
    ClipSlot& clip = clips_[slot.clipIndex];
    // 생성기 원본은 FIFO를 비우고, 다시 재생이면 생성기를 처음으로 되돌린다(3.57.8절).
    if (clip.generator != nullptr) {
        if (clip.generatorPlayed) {
            clip.generator->Reset();
        }

        clip.generatorPlayed = true;
        clip.fifoStart = 0;
        clip.fifoCount = 0;
        clip.generatorEnd = NoGeneratorEndFrame;
        // 생성 frame을 믹스 시간에 맞추는 생성기에 시작 frame을 알린다(3.57.44절 f7e).
        clip.generator->Started(frame, slot.sourceCursor);
    }

    slot.awaitingStream = clip.stream != nullptr && !clip.streamStartNow;
    if (!slot.awaitingStream) {
        PublishStart(index, slot, frame);
    }
}

void AudioMixer::UpdatePauseState(VoiceSlot& slot) noexcept {
    const bool wanted = slot.params.paused;
    switch (slot.pauseState) {
    case PauseState::Running:
    case PauseState::ResumingIn:
        if (wanted) {
            slot.pauseState = PauseState::PausingOut;
            slot.pauseGain.SetTarget(0.0f, PauseRampFrames(slot.pauseGain.Current(), 0.0f));
            slot.unreadDirty = true;
        }

        break;
    case PauseState::PausingOut:
    case PauseState::Paused:
        // 정지가 걸린 Paused voice는 다시 읽지 않는다(꼬리 없이 fade만 마친다 — 3.44.5절). 정지
        // fade를 마치고 효과의 꼬리를 내던 voice는 다시 낸다(3.72.2절).
        if (!wanted &&
            !(slot.pauseState == PauseState::Paused && slot.state == AudioVoiceState::Stopping &&
              !(slot.effects.sourceEnded && slot.effects.tailFade.Target() != 0.0f))) {
            slot.pauseState = PauseState::ResumingIn;
            slot.pauseGain.SetTarget(1.0f, PauseRampFrames(slot.pauseGain.Current(), 1.0f));
            slot.unreadDirty = true;
        }

        break;
    }
}

void AudioMixer::PublishUnread(uint32 index, const VoiceSlot& slot, uint64 asOfFrame) noexcept {
    // seqlock 쓰기: version을 홀수로 → release fence → 내용 → version을 짝수로(release).
    SharedVoice& shared = sharedVoices_[index];
    const uint32 version = AtomicLoad<MemoryOrder::Relaxed>(&shared.unreadVersion);
    AtomicStore<MemoryOrder::Relaxed>(&shared.unreadVersion, version + 1);
    AtomicThreadFence<MemoryOrder::Release>();
    AtomicStore<MemoryOrder::Relaxed>(&shared.unreadGeneration, slot.generation);
    AtomicStore<MemoryOrder::Relaxed>(&shared.unreadPaused,
                                      slot.pauseState == PauseState::Paused ? 1u : 0u);
    AtomicStore<MemoryOrder::Relaxed>(&shared.unreadFrames, slot.unreadFrames);
    AtomicStore<MemoryOrder::Relaxed>(&shared.unreadAsOfFrame, asOfFrame);
    AtomicStore<MemoryOrder::Release>(&shared.unreadVersion, version + 2);
}

void AudioMixer::PublishStart(uint32 index, VoiceSlot& slot, uint64 frame) noexcept {
    SharedVoice& shared = sharedVoices_[index];
    AtomicStore<MemoryOrder::Relaxed>(&shared.startMixFrame, frame);
    AtomicStore<MemoryOrder::Release>(&shared.startGeneration, slot.generation);
}

bool AudioMixer::StreamReadyToStart(const VoiceSlot& slot) const noexcept {
    const ClipSlot& clip = clips_[slot.clipIndex];
    const AudioStreamSnapshot snapshot = clip.stream->Snapshot();
    if (snapshot.state != AudioStreamState::Running) {
        return true;
    }

    uint32 wanted = StreamStartFrames;
    if (!slot.loop) {
        const uint32 remaining = clip.desc.frameCount - static_cast<uint32>(slot.sourceCursor);
        wanted = remaining < wanted ? remaining : wanted;
    }

    return snapshot.readable >= wanted;
}

uint32 AudioMixer::StreamRenderableFrames(VoiceSlot& slot, uint32 chunk,
                                          uint32 available) const noexcept {
    const ClipSlot& clip = clips_[slot.clipIndex];
    const uint32 needed = slot.resampler.InputFramesNeeded(chunk).Value();
    uint64 ringNeeded = needed;
    if (!slot.loop) {
        // 원본 끝 뒤는 0 꼬리라 링을 읽지 않는다.
        const int64 remaining =
            static_cast<int64>(clip.desc.frameCount) - static_cast<int64>(slot.sourceCursor);
        ringNeeded = remaining <= 0
                         ? 0
                         : (static_cast<uint64>(remaining) < needed ? static_cast<uint64>(remaining)
                                                                    : needed);
    }

    if (available >= ringNeeded) {
        return chunk;
    }

    // 끝까지의 PCM이 다 오지 않았으므로 0 꼬리도 없다 — 가진 입력으로 낼 수 있는 만큼이다.
    return slot.resampler.OutputFramesFor(available, chunk);
}

void AudioMixer::SignalStreamRefill() noexcept {
    if (config_.streamRefillSignal == nullptr) {
        return;
    }

    for (const VoiceSlot& slot : voices_) {
        if (slot.state != AudioVoiceState::Playing && slot.state != AudioVoiceState::Stopping) {
            continue;
        }

        const AudioStreamRing* ring = clips_[slot.clipIndex].stream;
        if (ring != nullptr && ring->State() == AudioStreamState::Running &&
            ring->ReadableFrames() < ring->CapacityFrames() / StreamRefillDivisor) {
            config_.streamRefillSignal->Signal();
            return;
        }
    }
}

void AudioMixer::ApplyCommand(const AudioRtCommand& command, uint64 frame) noexcept {
    const auto isValidBinding = [this](const AudioRtCommand& play) noexcept {
        if (play.clipIndex >= clips_.Size() || clips_[play.clipIndex].desc.channelCount == 0) {
            return false;
        }

        const AudioClipDesc& desc = clips_[play.clipIndex].desc;
        uint32 loopBegin = 0;
        uint32 loopEnd = 0;
        LoopRange(desc, loopBegin, loopEnd);
        return play.startFrame < desc.frameCount && (!play.loop || play.startFrame < loopEnd);
    };

    const uint32 typeIndex = static_cast<uint32>(command.type);
    if (command.type == AudioRtCommandType::SetMasterGain) {
        const float gain = ClampCounted(command.masterGain, 0.0f, MaxMasterGain, DefaultMasterGain,
                                        counters_.clampedParams);
        masterGain_.SetTarget(gain, command.rampFrames);
        return;
    }

    if (command.voice.index >= voices_.Size()) {
        ++counters_.staleCommands;
        return;
    }

    const uint32 index = command.voice.index;
    VoiceSlot& slot = voices_[index];
    const int32 delta = GenerationDelta(command.voice.generation, slot.generation);
    if (command.voice.generation == 0 || delta < 0) {
        ++counters_.staleCommands;
        return;
    }

    if (delta > 0) {
        AdoptLifetime(slot, command.voice.generation);
    }

    switch (command.type) {
    case AudioRtCommandType::Play:
        if (slot.state != AudioVoiceState::Prepared) {
            break;
        }

        // StopAll보다 먼저 만든 Play는 시작하지 않는다(3.23.4절).
        if (GenerationDelta(command.stopAllEpoch, processedStopAllEpoch_) < 0) {
            Finish(index, slot, AudioVoiceEndReason::StoppedAll, frame);
            return;
        }

        // 제어 API를 거치지 않은 손 명령의 clip 묶음을 거른다(시험 전용, PreparePlay와 같은 규칙).
        if (!isValidBinding(command)) {
            Finish(index, slot, AudioVoiceEndReason::StartFailed, frame);
            return;
        }

        StartVoice(index, slot, command, frame);
        return;
    case AudioRtCommandType::Stop:
        ApplyStop(index, slot, command.fadeFrames, command.stopTail, frame,
                  AudioVoiceEndReason::Stopped, true);
        return;
    case AudioRtCommandType::SetParams:
        // 두 최신값 경로(seqlock·SetParams)는 제어 순번으로 비교한다(3.23.2절).
        if (command.sequence <= slot.lastAppliedSequence) {
            break;
        }

        if (slot.state == AudioVoiceState::Prepared) {
            if (!slot.hasPendingParams || command.sequence > slot.pendingParamsSequence) {
                slot.params = command.params;
                slot.pendingParamsSequence = command.sequence;
                slot.hasPendingParams = true;
                return;
            }

            break;
        }

        if (slot.state == AudioVoiceState::Playing || slot.state == AudioVoiceState::Stopping) {
            ApplyParams(slot, command.params, command.rampFrames, false);
            slot.lastAppliedSequence = command.sequence;
            return;
        }

        break;
    case AudioRtCommandType::SetMasterGain:
        break;
    }

    ++counters_.ignoredCommands[typeIndex];
}

// --- RT 쪽: 렌더 ---

RenderBlockResult AudioMixer::RenderBlock(Span<const AudioRtCommand> commands,
                                          Span<float> interleavedOut) noexcept {
    ROCKS_ASSERT(platform::IsRealtimeAudioFloatingPointEnvironment());
    const uint32 blockFrames = config_.blockFrames;
    ROCKS_ASSERT(interleavedOut.Size() == static_cast<usize>(blockFrames) * OutputChannelCount());

    const uint64 blockStart = mixFrame_;
    const uint64 blockEnd = blockStart + blockFrames;
    // 블록 시작 순서: stop-all → stop mailbox → voice seqlock(파라미터·라우팅) → plan 채택 → 버스
    // seqlock → 명령(3.23.7절·3.45.6절). 라우팅·Play가 새 버스를 가리키면 그 plan도 보인다.
    ProcessStopAll(blockStart);
    ProcessMailboxes(blockStart);
    ProcessSeqlocks();
    AdoptPlan();
    ProcessBusSeqlocks();
    ProcessEffectSeqlocks();
    ProcessVoiceEffectSeqlocks();
    // 신호 버스 블록 시작(3.54.3절 — 이월 버퍼를 이번 블록으로).
    BeginSignalBlock();

    uint32 segmentStart = 0;
    uint32 segmentCount = 1;
    usize index = 0;
    for (; index < commands.Size(); ++index) {
        const AudioRtCommand& command = commands[index];
        ROCKS_ASSERT(command.mixFrame != ImmediateMixFrame);
        ROCKS_ASSERT(index == 0 || commands[index - 1].mixFrame < command.mixFrame ||
                     (commands[index - 1].mixFrame == command.mixFrame &&
                      commands[index - 1].sequence < command.sequence));
        if (command.mixFrame >= blockEnd) {
            break;
        }

        uint32 offset = 0;
        if (command.mixFrame < blockStart) {
            ++counters_.lateCommands;
            counters_.lateFrames += blockStart - command.mixFrame;
        } else {
            offset = static_cast<uint32>(command.mixFrame - blockStart);
        }

        if (offset != segmentStart) {
            if (segmentCount == MaxBlockSegments) {
                // 구간 상한: 이 명령부터 블록 안의 나머지는 다음 블록으로 미룬다.
                for (usize rest = index;
                     rest < commands.Size() && commands[rest].mixFrame < blockEnd; ++rest) {
                    ++counters_.deferredCommands;
                }

                break;
            }

            RenderSegment(segmentStart, offset - segmentStart);
            segmentStart = offset;
            ++segmentCount;
        }

        ApplyCommand(command, blockStart + offset);
    }

    RenderSegment(segmentStart, blockFrames - segmentStart);
    // envelope follower는 두 단계가 끝난 이번 블록 버퍼를 본다(3.54.3절).
    ProcessSignalFollowers();
    // 그래프 patch 링(3.57.44절 f7d)도 이번 블록 버퍼를 본다.
    ProcessSignalPatches();
    MeterSignalBuses();
    // plugin 블록 끝 hook(3.55.2절 — 모든 voice와 신호 버스 뒤, 믹스 버스 앞).
    if (spatializer_ != nullptr) {
        spatializer_->OnAllVoicesProcessed();
    }

    ProcessBuses();
    // 구간마다 모아 둔 마스터 gain 곡선을 Master 버스 출력에 곱한다(3.45.6절).
    const float* curve = masterGainCurve_.Channel(0);
    const PlanarView master = master_.View();
    for (uint32 channel = 0; channel < master.channelCount; ++channel) {
        float* samples = master.channels[channel];
        for (uint32 frame = 0; frame < master.frameCount; ++frame) {
            samples[frame] *= curve[frame];
        }
    }

    FinishMaster(interleavedOut);
    SignalStreamRefill();
    mixFrame_ = blockEnd;
    PublishBlockEnd();
    RenderBlockResult result;
    result.consumedCommands = static_cast<uint32>(index);
    return result;
}

void AudioMixer::RenderSegment(uint32 offset, uint32 frames) noexcept {
    if (frames == 0) {
        return;
    }

    // 두 단계(3.54.3절 — UE 이전 경로): 보통 voice(신호 send는 이번 블록 버퍼), 그다음 신호 버스
    // 원본 voice(이번 블록 버퍼를 읽고 신호 send는 다음 블록 버퍼).
    for (uint32 phase = 0; phase < 2; ++phase) {
        for (uint32 index = 0; index < voices_.Size(); ++index) {
            VoiceSlot& slot = voices_[index];
            if ((slot.state == AudioVoiceState::Playing ||
                 slot.state == AudioVoiceState::Stopping) &&
                IsSignalVoice(slot) == (phase == 1)) {
                RenderVoice(index, slot, offset, frames);
            }
        }
    }

    // 마스터 gain은 구간마다 곡선에 모아 둔다. 블록 중간의 SetMasterGain이 앞 구간을 바꾸지 않게
    // 한다. 곱은 버스 처리 뒤 Master 출력에 건다(3.45.6절).
    const PlanarView curve = masterGainCurve_.View().Slice(offset, frames);
    for (uint32 frame = 0; frame < frames; ++frame) {
        curve.channels[0][frame] = 1.0f;
    }

    masterGain_.Apply(curve);
}

void AudioMixer::PrimeGenerator(uint32 clipIndex, uint64 until) noexcept {
    ClipSlot& clip = clips_[clipIndex];
    const PlanarView fifo = generatorFifos_[clipIndex].View();
    while (clip.generatorEnd == NoGeneratorEndFrame && clip.fifoStart + clip.fifoCount < until) {
        const uint64 wanted = until - (clip.fifoStart + clip.fifoCount);
        const uint32 room = GeneratorFifoFrames - clip.fifoCount;
        ROCKS_ASSERT(room != 0);
        const uint32 frames = wanted < room ? static_cast<uint32>(wanted) : room;
        clip.generator->Generate(fifo.Slice(clip.fifoCount, frames));
        clip.fifoCount += frames;
        clip.generatorEnd = clip.generator->EndFrame();
    }
}

uint32 AudioMixer::FillInput(VoiceSlot& slot, uint32 frames) noexcept {
    const ClipSlot& clip = clips_[slot.clipIndex];
    if (clip.generator != nullptr) {
        // FIFO의 cursor부터 복사한다(PrimeGenerator가 채웠다). 끝 뒤는 0이다.
        const PlanarView fifo = generatorFifos_[slot.clipIndex].View();
        const uint64 offset = slot.sourceCursor - clip.fifoStart;
        const uint64 held = clip.fifoCount > offset ? clip.fifoCount - offset : 0;
        const uint32 copied = held < frames ? static_cast<uint32>(held) : frames;
        for (uint32 channel = 0; channel < clip.desc.channelCount; ++channel) {
            float* target = inputScratch_.Channel(channel);
            const float* source = fifo.channels[channel] + offset;
            for (uint32 frame = 0; frame < frames; ++frame) {
                target[frame] = frame < copied ? source[frame] : 0.0f;
            }
        }

        return frames;
    }

    if (clip.stream != nullptr) {
        // 링은 재생 순서(loop면 감은 순서)라 앞에서부터 읽는다. non-loop의 끝 뒤는 0 꼬리다.
        uint32 ringFrames = frames;
        if (!slot.loop) {
            const uint64 cursor = slot.sourceCursor;
            const uint64 remaining =
                cursor < clip.desc.frameCount ? clip.desc.frameCount - cursor : 0;
            ringFrames = remaining < frames ? static_cast<uint32>(remaining) : frames;
        }

        const PlanarView input = WithChannels(inputScratch_.View(frames), clip.desc.channelCount);
        clip.stream->Peek(ringFrames, input);
        for (uint32 channel = 0; channel < clip.desc.channelCount; ++channel) {
            float* target = input.channels[channel];
            for (uint32 frame = ringFrames; frame < frames; ++frame) {
                target[frame] = 0.0f;
            }
        }

        return frames;
    }

    const AudioClipDesc& desc = clip.desc;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    LoopRange(desc, loopBegin, loopEnd);
    for (uint32 channel = 0; channel < desc.channelCount; ++channel) {
        const float* source = desc.channels[channel];
        float* target = inputScratch_.Channel(channel);
        uint64 cursor = slot.sourceCursor;
        for (uint32 frame = 0; frame < frames; ++frame) {
            if (slot.loop) {
                target[frame] = source[cursor];
                ++cursor;
                if (cursor >= loopEnd) {
                    cursor = loopBegin;
                }
            } else {
                // 끝 뒤는 0 꼬리다(3.22.5절).
                target[frame] = cursor < desc.frameCount ? source[cursor] : 0.0f;
                ++cursor;
            }
        }
    }

    return frames;
}

void AudioMixer::AdvanceCursor(VoiceSlot& slot, uint32 consumed) noexcept {
    ClipSlot& generatorClip = clips_[slot.clipIndex];
    if (generatorClip.generator != nullptr) {
        // 소비한 frame을 FIFO 앞에서 버린다(남은 앞 읽기 frame을 앞으로 옮긴다).
        slot.sourceCursor += consumed;
        const uint64 drop = slot.sourceCursor - generatorClip.fifoStart;
        const uint32 dropped =
            drop < generatorClip.fifoCount ? static_cast<uint32>(drop) : generatorClip.fifoCount;
        const uint32 kept = generatorClip.fifoCount - dropped;
        if (dropped != 0 && kept != 0) {
            const PlanarView fifo = generatorFifos_[slot.clipIndex].View();
            for (uint32 channel = 0; channel < generatorClip.desc.channelCount; ++channel) {
                platform::MemoryMove(fifo.channels[channel], fifo.channels[channel] + dropped,
                                     static_cast<usize>(kept) * sizeof(float));
            }
        }

        generatorClip.fifoStart += dropped;
        generatorClip.fifoCount = kept;
        return;
    }

    AudioStreamRing* stream = clips_[slot.clipIndex].stream;
    if (stream != nullptr) {
        // 링에서 온 frame만 버린다(non-loop의 끝 뒤 0 꼬리는 링에 없다).
        uint64 fromRing = consumed;
        if (!slot.loop) {
            const uint64 frameCount = clips_[slot.clipIndex].desc.frameCount;
            const uint64 remaining =
                slot.sourceCursor < frameCount ? frameCount - slot.sourceCursor : 0;
            fromRing = remaining < fromRing ? remaining : fromRing;
        }

        stream->Consume(static_cast<uint32>(fromRing));
    }

    slot.sourceCursor += consumed;
    if (!slot.loop) {
        return;
    }

    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    LoopRange(clips_[slot.clipIndex].desc, loopBegin, loopEnd);
    if (slot.sourceCursor >= loopEnd) {
        slot.sourceCursor = loopBegin + (slot.sourceCursor - loopEnd) % (loopEnd - loopBegin);
    }
}

bool AudioMixer::SkipsStarvation(const VoiceSlot& slot) const noexcept {
    return clips_[slot.clipIndex].streamSkip || slot.skipUntilFed;
}

void AudioMixer::PayStreamSkip(VoiceSlot& slot) noexcept {
    const ClipSlot& clip = clips_[slot.clipIndex];
    uint64 wanted = static_cast<uint64>(slot.skipDebt);
    bool reachesEnd = false;
    if (!slot.loop) {
        // non-loop는 끝까지만 건너뛴다. 빚이 끝을 넘으면 남은 빚은 버린다.
        const uint64 frameCount = clip.desc.frameCount;
        const uint64 remaining =
            slot.sourceCursor < frameCount ? frameCount - slot.sourceCursor : 0;
        if (wanted >= remaining) {
            wanted = remaining;
            reachesEnd = true;
        }
    }

    const uint64 readable = clip.stream->Snapshot().readable;
    const uint64 skipped = wanted < readable ? wanted : readable;
    if (skipped > 0) {
        AdvanceCursor(slot, static_cast<uint32>(skipped));
        counters_.streamSkippedFrames += skipped;
        // 건너뛴 자리라 이전 frame 보간을 잇지 않는다.
        slot.resampler.Reset();
    }

    slot.skipDebt -= static_cast<double>(skipped);
    if (reachesEnd && skipped == wanted) {
        slot.skipDebt = 0.0;
    }
}

void AudioMixer::RenderVoiceOutput(uint32 index, VoiceSlot& slot, const PlanarView& voice,
                                   uint32 offset, bool pauseRamping) noexcept {
    const uint32 rendered = voice.frameCount;
    const uint32 sourceChannels = voice.channelCount;
    const uint32 outputs = OutputChannelCount();
    const bool hasEffects = slot.effects.bound.count != 0;
    // PreEffect 신호 send(3.54.3절): 재생 gain 앞 사본에 정지 fade·일시정지 gain만
    // 곱한다(같은 시작 ramp 상태의 사본으로).
    if (HasSignalSend(slot, AudioSignalStage::PreEffect)) {
        const PlanarView early = WithChannels(signalPreScratch_.View(rendered), sourceChannels);
        CopyView(early, voice);
        GainRamp fade = slot.fade;
        fade.Apply(early);
        if (hasEffects) {
            GainRamp output = slot.effects.tailFade;
            output.Apply(early);
        }

        if (pauseRamping) {
            GainRamp pause = slot.pauseGain;
            pause.Apply(early);
        }

        MixSignalSends(slot, early, AudioSignalStage::PreEffect, offset, rendered);
    }

    // UE 순서(3.45.5절): gain·fade·pause gain까지가 pre, 필터와 감쇠 뒤가 post다.
    slot.gain.Apply(voice);
    slot.fade.Apply(voice);
    // 효과는 재생 gain 뒤, PostEffect send와 필터 앞이다(3.72.2절). 일시정지 gain은 효과 뒤라
    // 꼬리도 함께 줄어든다.
    if (hasEffects) {
        RunVoiceEffects(slot, voice);
    }

    if (pauseRamping) {
        slot.pauseGain.Apply(voice);
    }

    MixSignalSends(slot, voice, AudioSignalStage::PostEffect, offset, rendered);

    const bool hasPre = HasPreSend(slot);
    const PlanarView pre = WithChannels(preScratch_.View(rendered), sourceChannels);
    if (hasPre) {
        CopyView(pre, voice);
    }

    slot.lowPass.Process(voice);
    slot.highPass.Process(voice);
    slot.attenuation.Apply(voice);
    MeterVoice(index, slot.generation, voice);
    // plugin voice(3.55.2절): 필터·감쇠 뒤 소스를 plugin에 넘긴다. external이면 출력을
    // 쓰지 않는다(send 소스는 2D 맵 — ApplyParams).
    const bool pluginOutput = slot.spatialized && !spatializerExternal_;
    const PlanarView pluginOut =
        WithChannels(spatializerOut_.View(rendered), SpatializerOutputChannels);
    if (slot.spatialized) {
        Clear(pluginOut);
        spatializer_->Process(index, slot.spatial, voice, pluginOut);
    }

    MixSignalSends(slot, pluginOutput ? pluginOut : voice, AudioSignalStage::PostAttenuation,
                   offset, rendered);
    // 앰비소닉 버스 인코드(3.55.3절): 패닝 전 소스(plugin voice의 post는 plugin
    // stereo의 FL·FR 위치)을 FOA로 바꾼다. 이득 ramp는 두 지점 모두 사본으로 쓰고 한
    // 번 진행한다.
    const bool foaPostWanted = HasAmbisonicSend(slot, AudioSendStage::PostAttenuation);
    const bool foaPreWanted = hasPre && HasAmbisonicSend(slot, AudioSendStage::PreAttenuation);
    const PlanarView foaPost = foaPost_.View(rendered);
    const PlanarView foaPre = foaPre_.View(rendered);
    if (foaPostWanted) {
        if (pluginOutput) {
            EncodeSpatializerFoa(pluginOut, foaPost);
        } else {
            EncodeFoa(slot, voice, foaPost);
        }
    }

    if (foaPreWanted) {
        EncodeFoa(slot, pre, foaPre);
    }

    for (uint32 source = 0; source < sourceChannels; ++source) {
        for (GainRamp& gain : slot.encodeGains[source]) {
            gain.Advance(rendered);
        }
    }
    // pre는 같은 시작 ramp 상태의 사본으로 pan한다(두 단계가 같은 채널 맵 구간).
    // 0인 칸은 건너뛴다(activeOutputs — 3.50.4절). pre는 쓰는 칸만 복사한다.
    GainRamp preGains[MaxClipChannels][MaxOutputChannels];
    if (hasPre) {
        for (uint32 source = 0; source < sourceChannels; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                if ((slot.activeOutputs[source] >> output) & 1u) {
                    preGains[source][output] = slot.channelGains[source][output];
                }
            }
        }
    }

    const PlanarView postPan = WithChannels(postPan_.View(rendered), outputs);
    Clear(postPan);
    if (pluginOutput) {
        // plugin stereo를 출력 2D 맵으로 섞는다(방위각 패닝·spread·비공간화 섞기
        // 없음). 채널 이득은 pre 패닝만 쓰므로 진행만 한다.
        for (uint32 side = 0; side < SpatializerOutputChannels; ++side) {
            for (uint32 output = 0; output < outputs; ++output) {
                const float gain = spatializerMap_.gains[side][output];
                if (gain == 0.0f) {
                    continue;
                }

                const float* from = pluginOut.channels[side];
                float* to = postPan.channels[output];
                for (uint32 frame = 0; frame < rendered; ++frame) {
                    to[frame] += gain * from[frame];
                }
            }
        }

        for (uint32 source = 0; source < sourceChannels; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                if ((slot.activeOutputs[source] >> output) & 1u) {
                    slot.channelGains[source][output].Advance(rendered);
                }
            }
        }
    } else {
        for (uint32 source = 0; source < sourceChannels; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                if ((slot.activeOutputs[source] >> output) & 1u) {
                    slot.channelGains[source][output].MixAdd(voice.channels[source],
                                                             postPan.channels[output], rendered);
                }
            }
        }
    }

    const PlanarView prePan = WithChannels(prePan_.View(rendered), outputs);
    if (hasPre) {
        Clear(prePan);
        for (uint32 source = 0; source < sourceChannels; ++source) {
            for (uint32 output = 0; output < outputs; ++output) {
                if ((slot.activeOutputs[source] >> output) & 1u) {
                    preGains[source][output].MixAdd(pre.channels[source], prePan.channels[output],
                                                    rendered);
                }
            }
        }
    }

    MixSends(slot, postPan, hasPre ? &prePan : nullptr, foaPostWanted ? &foaPost : nullptr,
             foaPreWanted ? &foaPre : nullptr, offset, rendered);
}

void AudioMixer::RenderVoice(uint32 index, VoiceSlot& slot, uint32 offset, uint32 frames) noexcept {
    const AudioClipDesc& desc = clips_[slot.clipIndex].desc;
    const bool signalSource = clips_[slot.clipIndex].signal;
    const bool generatorSource = clips_[slot.clipIndex].generator != nullptr;
    AudioStreamRing* stream = clips_[slot.clipIndex].stream;
    const uint32 sourceChannels = desc.channelCount;
    const uint64 segmentStartFrame = mixFrame_ + offset;
    // 일시정지로 미룬 시작(3.44.5절): 풀린 구간에서 최신 파라미터를 ramp 없이 맞추고 시작한다.
    if (slot.startDeferred) {
        if (slot.params.paused) {
            return;
        }

        slot.startDeferred = false;
        ApplyParams(slot, slot.params, 0, true);
        BeginPlayback(index, slot, segmentStartFrame);
    }

    // 시작 대기(3.40.1절 — UE IsPreparedToInit): 수위를 채우거나 끝 상태가 될 때까지 소리도 cursor
    // 진행도 없다. 채운 구간에서 시작 시각을 출판한다. 일시정지 중에는 시작하지 않고 대기 frame도
    // 세지 않는다.
    if (slot.awaitingStream) {
        if (slot.params.paused) {
            return;
        }

        if (!StreamReadyToStart(slot)) {
            counters_.streamStartDelayFrames += frames;
            return;
        }

        slot.awaitingStream = false;
        PublishStart(index, slot, segmentStartFrame);
    }

    UpdatePauseState(slot);
    VoiceEffectState& effects = slot.effects;
    const bool hasEffects = effects.bound.count != 0;
    uint32 produced = 0;
    while (produced < frames) {
        if (slot.pauseState == PauseState::Paused) {
            // 원본을 읽지 않는다: 리샘플러·커서·스트림·필터·gain ramp가 멈춘다. 정지 fade만 진행해
            // 소리 없이 끝낸다(3.44.5절).
            const uint32 rest = frames - produced;
            // 정지를 마치고 효과의 꼬리만 내던 voice는 멈춰 둔다(3.72.2절).
            const bool tailing = effects.sourceEnded && effects.tailFade.Target() != 0.0f;
            if (slot.state == AudioVoiceState::Stopping && !tailing) {
                GainRamp& stopFade = effects.cutStop ? effects.tailFade : slot.fade;
                const uint32 fadeRemaining = stopFade.RemainingFrames();
                if (fadeRemaining <= rest) {
                    Finish(index, slot, slot.stopReason,
                           segmentStartFrame + produced + fadeRemaining);
                    return;
                }

                stopFade.Advance(rest);
            }

            // 소리를 내지 않으니 빠지는 send는 바로 비운다(3.45.5절).
            FreeFinishedSends(slot, true);
            AdvanceSignalSends(slot, rest);
            slot.unreadFrames += rest;
            produced = frames;
            break;
        }

        // 굶음 Skip 빚은 끝 판정 전에 갚는다(갚으면 cursor가 움직인다 — 3.46.11절).
        if (stream != nullptr && slot.skipDebt >= 1.0 && !effects.sourceEnded) {
            PayStreamSkip(slot);
        }

        uint32 chunk = frames - produced;
        // 요구 입력이 scratch를 넘으면 출력을 줄인다(pitch·rate 비율이 크면).
        uint32 needed = effects.sourceEnded ? 0u : slot.resampler.InputFramesNeeded(chunk).Value();
        while (needed > MaxBlockFrames && chunk > 1) {
            chunk /= 2;
            needed = slot.resampler.InputFramesNeeded(chunk).Value();
        }

        // 생성기 원본은 이 조각의 입력을 먼저 생성해 끝(EndFrame)을 안다(3.57.8절).
        if (generatorSource && !effects.sourceEnded) {
            PrimeGenerator(slot.clipIndex, slot.sourceCursor + needed);
        }

        // 끝 판정(3.22.5절): 자연 끝은 다음 출력 위치가 원본 끝 이상이 되는 frame, fade 끝은 fade
        // 길이를 다 낸 다음 frame이다. 같은 frame이면 자연 끝이 이긴다. 생성기는 끝을 알 때만이다.
        AudioVoiceEndReason ending = AudioVoiceEndReason::None;
        const bool endKnown =
            !generatorSource || clips_[slot.clipIndex].generatorEnd != NoGeneratorEndFrame;
        if (!slot.loop && endKnown && !effects.sourceEnded) {
            const uint64 sourceFrames =
                generatorSource ? clips_[slot.clipIndex].generatorEnd : desc.frameCount;
            const int64 remaining =
                static_cast<int64>(sourceFrames) - static_cast<int64>(slot.sourceCursor);
            // 신호 버스 원본은 리샘플하지 않는다(남은 frame = 출력 frame).
            const uint32 before = signalSource ? static_cast<uint32>(remaining > 0 ? remaining : 0)
                                               : slot.resampler.OutputFramesBefore(remaining);
            if (before <= chunk) {
                chunk = before;
                ending = AudioVoiceEndReason::NaturalEnd;
            }
        }

        if (slot.state == AudioVoiceState::Stopping && !effects.cutStop && !effects.sourceEnded) {
            const uint32 fadeRemaining = slot.fade.RemainingFrames();
            if (fadeRemaining < chunk ||
                (fadeRemaining == chunk && ending == AudioVoiceEndReason::None)) {
                chunk = fadeRemaining;
                ending = slot.stopReason;
            }
        }

        // 효과 voice는 꼬리 상한과, 꼬리까지 끝내는 fade의 끝에서 자른다(3.72.2절).
        bool outputEnded = false;
        if (hasEffects) {
            if (effects.sourceEnded && effects.tailFade.Target() != 0.0f &&
                config_.maxTailFrames - effects.tailFrames < chunk) {
                chunk = static_cast<uint32>(config_.maxTailFrames - effects.tailFrames);
            }

            if (effects.tailFade.Target() == 0.0f && effects.tailFade.RemainingFrames() <= chunk) {
                if (effects.tailFade.RemainingFrames() < chunk) {
                    ending = AudioVoiceEndReason::None;
                }

                chunk = effects.tailFade.RemainingFrames();
                outputEnded = true;
            }
        }

        // pause fade가 끝나는 frame에서 자른다(같은 frame의 자연 끝·정지 fade 끝이 이긴다).
        const bool pauseRamping =
            slot.pauseState == PauseState::PausingOut || slot.pauseState == PauseState::ResumingIn;
        if (pauseRamping && slot.pauseGain.RemainingFrames() < chunk) {
            chunk = slot.pauseGain.RemainingFrames();
            ending = AudioVoiceEndReason::None;
            outputEnded = false;
        }

        if (chunk > 0 && effects.sourceEnded) {
            // 원본이 끝난 뒤에는 0을 넣고 효과의 꼬리를 낸다(3.72.2절).
            const PlanarView voice = WithChannels(voiceScratch_.View(chunk), sourceChannels);
            Clear(voice);
            RenderVoiceOutput(index, slot, voice, offset + produced, pauseRamping);
            effects.tailFrames += chunk;
            produced += chunk;
        } else if (chunk > 0) {
            // 스트림 원본은 링에 있는 만큼만 낸다(3.40.1절 굶음). 수와 상태는 한 스냅숏에서 읽는다
            // (끝 판정이 그 사이의 마지막 Write·MarkEnded를 "모자람"으로 보지 않게).
            AudioStreamSnapshot snapshot;
            if (stream != nullptr) {
                snapshot = stream->Snapshot();
            }

            const uint32 rendered =
                stream != nullptr ? StreamRenderableFrames(slot, chunk, snapshot.readable) : chunk;
            if (rendered > 0) {
                // SkipToNow는 처음 PCM이 오면 끝난다(그 뒤 굶음은 clip 정책 — 3.46.11절).
                slot.skipUntilFed = false;
                const PlanarView voice = WithChannels(voiceScratch_.View(rendered), sourceChannels);
                if (signalSource) {
                    // 신호 버스 원본(3.54.3절): 이번 블록 버퍼의 같은 구간을 읽는다(리샘플·pitch
                    // 없음).
                    FillSignalInput(slot, voice, offset + produced);
                    if (!slot.loop) {
                        slot.sourceCursor += rendered;
                    }
                } else {
                    needed = slot.resampler.InputFramesNeeded(rendered).Value();
                    FillInput(slot, needed);
                    const PlanarView input =
                        WithChannels(inputScratch_.View(needed), sourceChannels);
                    const uint32 consumed = slot.resampler.Process(input, voice).Value();
                    AdvanceCursor(slot, consumed);
                }

                RenderVoiceOutput(index, slot, voice, offset + produced, pauseRamping);
            }

            if (rendered < chunk) {
                // 굶은 구간은 무음이다. 리샘플러·cursor·필터·gain은 멈추고(이어 재생), fade만
                // 진행해 Stop·StopAll·종료 drain이 생산자와 상관없이 끝나게 한다. 자연 끝은 PCM이
                // 올 때까지 미룬다. 끝 상태(Failed, 또는 Ended인데 모자람)면 스트림 실패로 끝낸다.
                const uint32 silent = chunk - rendered;
                counters_.streamStarvedFrames += silent;
                // Skip 정책은 굶은 mix frame만큼 원본 frame 빚을 쌓는다(PCM이 오면 갚는다).
                if (SkipsStarvation(slot)) {
                    slot.skipDebt += static_cast<double>(silent) * slot.resampler.FrameRatio();
                }

                if (hasEffects) {
                    // 효과가 있으면 굶은 동안에도 0을 넣고 돌린다(메아리가 끊기지 않게 —
                    // 3.72.2절).
                    const PlanarView quiet =
                        WithChannels(voiceScratch_.View(silent), sourceChannels);
                    Clear(quiet);
                    RenderVoiceOutput(index, slot, quiet, offset + produced + rendered,
                                      pauseRamping);
                } else {
                    if (slot.state == AudioVoiceState::Stopping) {
                        slot.fade.Advance(silent);
                    }

                    if (pauseRamping) {
                        slot.pauseGain.Advance(silent);
                    }

                    // 빠지는 send만 진행한다(무음이라 끝나면 비운다 — 3.45.5절).
                    AdvanceRemovingSends(slot, silent);
                    AdvanceSignalSends(slot, silent);
                }

                if (ending == AudioVoiceEndReason::NaturalEnd) {
                    ending = AudioVoiceEndReason::None;
                }

                if (ending == AudioVoiceEndReason::None &&
                    snapshot.state != AudioStreamState::Running) {
                    ending = AudioVoiceEndReason::StreamFailed;
                }
            }

            produced += chunk;
        }

        if (ending != AudioVoiceEndReason::None && hasEffects) {
            EndVoiceSource(index, slot, ending);
        } else if (ending != AudioVoiceEndReason::None) {
            Finish(index, slot, ending, segmentStartFrame + produced);
            return;
        }

        if (outputEnded) {
            Finish(index, slot, effects.sourceEnded ? effects.endReason : slot.stopReason,
                   segmentStartFrame + produced);
            return;
        }

        if (effects.sourceEnded && effects.tailFade.Target() != 0.0f) {
            const uint64 hold = VoiceTailHoldFrames(slot);
            if (effects.silentFrames >= hold) {
                // 조각을 어떻게 나눠도 같은 frame에 끝난다(기준이 줄었으면 이 조각의 시작까지만
                // 앞당긴다).
                const uint64 extra = effects.silentFrames - hold;
                Finish(index, slot, effects.endReason,
                       segmentStartFrame + produced - (extra < chunk ? extra : chunk));
                return;
            }

            if (effects.tailFrames >= config_.maxTailFrames) {
                effects.tailFade.SetTarget(0.0f, DefaultStopFadeFrames);
            }
        }

        if (pauseRamping && slot.pauseGain.RemainingFrames() == 0) {
            slot.pauseState = slot.pauseState == PauseState::PausingOut ? PauseState::Paused
                                                                        : PauseState::Running;
            slot.unreadDirty = true;
        }
    }

    FreeFinishedSends(slot, false);
    // 읽지 않은 누적은 바뀌었거나 일시정지 중일 때만 게시한다(Running이면 값이 그대로다).
    if (slot.pauseState != PauseState::Running || slot.unreadDirty) {
        PublishUnread(index, slot, segmentStartFrame + frames);
        slot.unreadDirty = false;
    }
}

void AudioMixer::FinishMaster(Span<float> interleavedOut) noexcept {
    const PlanarView view = master_.View();
    const uint32 channels = view.channelCount;
    // 비유한 표본은 limiter 앞에서 0으로 바꾸고 센다(limiter 상태를 오염시키지 않게).
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* samples = view.channels[channel];
        for (uint32 frame = 0; frame < view.frameCount; ++frame) {
            if (!math::IsFinite(samples[frame])) {
                ++counters_.nonFiniteSamples;
                samples[frame] = 0.0f;
            }
        }
    }

    if (config_.masterLimiterEnabled) {
        limiter_.Process(view);
    }

    // [−1, 1] 밖은 잘라 센다(UE도 출력에서 자른다 — AU2 int16 변환이 넘치지 않게).
    for (uint32 channel = 0; channel < channels; ++channel) {
        const float* samples = view.channels[channel];
        for (uint32 frame = 0; frame < view.frameCount; ++frame) {
            float value = samples[frame];
            if (value > 1.0f || value < -1.0f) {
                ++counters_.clippedSamples;
                value = value > 1.0f ? 1.0f : -1.0f;
            }

            interleavedOut[static_cast<usize>(frame) * channels + channel] = value;
        }
    }

    const Span<const float> output(interleavedOut.Data(), interleavedOut.Size());
    WriteCapture(output);
    WriteOutputPatches(output);
}

void AudioMixer::WriteCapture(Span<const float> interleaved) noexcept {
    // 새 캡처를 채택한다(쓴 수 0을 ack보다 먼저 게시 — 제어 쪽이 ack를 보면 0부터 본다).
    const uint64 serial = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&captureSerial_);
    if (serial != rtCaptureSerial_) {
        rtCaptureSerial_ = serial;
        rtCaptureData_ = reinterpret_cast<float*>(static_cast<uptr>(
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&captureAddress_)));
        rtCaptureCapacity_ = static_cast<usize>(
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&captureCapacity_));
        rtCaptureWritten_ = 0;
        platform::AtomicStore<platform::MemoryOrder::Release>(&captureWritten_, uint64{0});
        platform::AtomicStore<platform::MemoryOrder::Release>(&captureAck_, serial);
    }

    if (rtCaptureData_ == nullptr || rtCaptureWritten_ >= rtCaptureCapacity_) {
        return;
    }

    const usize room = rtCaptureCapacity_ - rtCaptureWritten_;
    const usize count = interleaved.Size() < room ? interleaved.Size() : room;
    for (usize index = 0; index < count; ++index) {
        rtCaptureData_[rtCaptureWritten_ + index] = interleaved[index];
    }

    rtCaptureWritten_ += count;
    platform::AtomicStore<platform::MemoryOrder::Release>(&captureWritten_,
                                                          static_cast<uint64>(rtCaptureWritten_));
    // 다 차면 이 캡처를 놓는다(그 뒤 RT는 버퍼를 보지 않는다).
    if (rtCaptureWritten_ >= rtCaptureCapacity_) {
        rtCaptureData_ = nullptr;
    }
}

Result<void> AudioMixer::StartCapture(float* samples, usize sampleCount) noexcept {
    if (samples == nullptr || sampleCount == 0 || sampleCount % OutputChannelCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsCaptureActive()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    platform::AtomicStore<platform::MemoryOrder::Relaxed>(
        &captureAddress_, static_cast<uint64>(reinterpret_cast<uptr>(samples)));
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&captureCapacity_,
                                                          static_cast<uint64>(sampleCount));
    controlCaptureSerial_ = captureSerial_ + 1;
    controlCaptureCapacity_ = sampleCount;
    platform::AtomicStore<platform::MemoryOrder::Release>(&captureSerial_, controlCaptureSerial_);
    return Result<void>::Success();
}

usize AudioMixer::CaptureSamplesWritten() const noexcept {
    if (controlCaptureSerial_ == 0 || platform::AtomicLoad<platform::MemoryOrder::Acquire>(
                                          &captureAck_) != controlCaptureSerial_) {
        return 0;
    }

    return static_cast<usize>(
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&captureWritten_));
}

bool AudioMixer::IsCaptureActive() const noexcept {
    return controlCaptureSerial_ != 0 && CaptureSamplesWritten() < controlCaptureCapacity_;
}

Result<usize> AudioMixer::StopCapture() noexcept {
    if (!IsCaptureActive()) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    // 쓴 수를 먼저 읽는다(그만큼은 완성된 표본이다). 빈 캡처 serial을 RT가 채택하기 전까지 RT가 더
    // 쓸 수 있지만 그 표본은 돌려주지 않는다.
    const usize written = CaptureSamplesWritten();
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&captureAddress_, uint64{0});
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&captureCapacity_, uint64{0});
    controlCaptureSerial_ = captureSerial_ + 1;
    controlCaptureCapacity_ = 0;
    platform::AtomicStore<platform::MemoryOrder::Release>(&captureSerial_, controlCaptureSerial_);
    return Result<usize>::Success(written);
}

bool AudioMixer::IsCaptureReleased() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&captureAck_) ==
           controlCaptureSerial_;
}

void AudioMixer::SetBusMetering(bool enabled) noexcept {
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMetering_, enabled ? 1u : 0u);
}

void AudioMixer::ResetBusMeters() noexcept {
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(
        &busMeterEpoch_, platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterEpoch_) + 1);
}

void AudioMixer::SetVoiceMetering(bool enabled) noexcept {
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&voiceMetering_, enabled ? 1u : 0u);
}

void AudioMixer::MeterVoice(uint32 index, uint32 generation, const PlanarView& voice) noexcept {
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&voiceMetering_) == 0) {
        return;
    }

    float peak = 0.0f;
    for (uint32 channel = 0; channel < voice.channelCount; ++channel) {
        const float* samples = voice.channels[channel];
        for (uint32 frame = 0; frame < voice.frameCount; ++frame) {
            const float value = math::Abs(samples[frame]);
            peak = value > peak ? value : peak;
        }
    }

    // 읽고 쓰는 사이에 제어가 0으로 바꾸면 이미 준 값을 한 번 더 준다(진단용이라 괜찮다).
    uint64& word = sharedVoices_[index].peak;
    const uint64 previous = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&word);
    if (static_cast<uint32>(previous >> 32) == generation) {
        const float before = platform::BitCast<float>(static_cast<uint32>(previous));
        peak = before > peak ? before : peak;
    }

    platform::AtomicStore<platform::MemoryOrder::Relaxed>(
        &word, (static_cast<uint64>(generation) << 32) | platform::BitCast<uint32>(peak));
}

float AudioMixer::TakeVoicePeak(AudioVoiceHandle voice) noexcept {
    if (voice.generation == 0 || voice.index >= sharedVoices_.Size()) {
        return 0.0f;
    }

    uint64& word = sharedVoices_[voice.index].peak;
    const uint64 value = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&word);
    if (static_cast<uint32>(value >> 32) != voice.generation) {
        return 0.0f;
    }

    return platform::BitCast<float>(static_cast<uint32>(
        platform::AtomicExchange<platform::MemoryOrder::Relaxed>(&word, uint64{0})));
}

AudioBusMeter AudioMixer::BusMeter(AudioBusHandle bus) const noexcept {
    const usize base = static_cast<usize>(bus.index) * BusMeterWordCount;
    if (base + BusMeterWordCount > busMeterWords_.Size() ||
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterWords_[base]) !=
            bus.generation) {
        return {};
    }

    AudioBusMeter meter;
    meter.peak = platform::BitCast<float>(
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterWords_[base + 1]));
    meter.rms = platform::BitCast<float>(
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterWords_[base + 2]));
    return meter;
}

void AudioMixer::PublishBlockEnd() noexcept {
    uint64 words[CounterSnapshotWords] = {};
    uint32 next = 0;
    words[next++] = counters_.lateCommands;
    words[next++] = counters_.lateFrames;
    words[next++] = counters_.deferredCommands;
    words[next++] = counters_.staleCommands;
    for (const uint64 ignored : counters_.ignoredCommands) {
        words[next++] = ignored;
    }

    words[next++] = counters_.clampedParams;
    words[next++] = counters_.nonFiniteSamples;
    words[next++] = counters_.clippedSamples;
    words[next++] = counters_.skippedSeqlockReads;
    words[next++] = counters_.streamStarvedFrames;
    words[next++] = counters_.streamStartDelayFrames;
    words[next++] = counters_.streamSkippedFrames;
    // 일시정지 voice 수는 블록 끝의 현재값이다(3.44.5절).
    uint64 paused = 0;
    uint64 spatialized = 0;
    uint64 soundfield = 0;
    for (const VoiceSlot& slot : voices_) {
        const bool live =
            slot.state == AudioVoiceState::Playing || slot.state == AudioVoiceState::Stopping;
        if (live && (slot.pauseState == PauseState::Paused || slot.startDeferred ||
                     (slot.awaitingStream && slot.params.paused))) {
            ++paused;
        }

        spatialized += live && slot.spatialized ? 1u : 0u;
        soundfield += live && slot.params.panMode == AudioPanMode::Soundfield ? 1u : 0u;
    }

    counters_.pausedVoices = paused;
    counters_.spatializerVoices = spatialized;
    counters_.ambisonicVoices = soundfield;
    words[next++] = counters_.pausedVoices;
    words[next++] = counters_.staleBusSends;
    words[next++] = counters_.staleSignalBusUses;
    words[next++] = counters_.cutBusSends;
    words[next++] = counters_.activeBuses;
    words[next++] = counters_.effectsProcessed;
    words[next++] = counters_.disabledBuses;
    words[next++] = counters_.activeEffects;
    words[next++] = counters_.spatializerVoices;
    words[next++] = counters_.ambisonicVoices;
    words[next++] = counters_.ambisonicBuses;
    words[next++] = counters_.spatialParamsStale;
    words[next++] = counters_.effectResets;
    for (uint32 word = 0; word < CounterSnapshotWords; ++word) {
        AtomicStore<MemoryOrder::Relaxed>(&counterSnapshot_[word], words[word]);
    }

    // ACK: 이 블록이 끝났다. 이번 블록에 terminal을 낸 voice는 RT가 더 건드리지 않는다.
    AtomicStore<MemoryOrder::Release>(&completedMixFrame_, mixFrame_);
}

} // namespace rocks::audio
