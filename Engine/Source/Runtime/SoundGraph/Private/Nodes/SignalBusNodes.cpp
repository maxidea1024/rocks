#include "SoundNodeList.h"

#include <Audio/AudioSignalPatchRing.h>
#include <Core/Diagnostics/Log.h>
#include <SoundGraph/SoundGraphServices.h>

// 신호 버스 Read·Write 노드다(Docs/Design/AudioSystem 3.57.44절 f7d — UE Audio Bus Reader·Writer).
// 설정 ints[0]은 채널(1·2·4·6·8), ints[1]은 프로그램 신호 버스 칸 번호(−1 = 없음)다. 노드 자원이
// 생성 때(제어 쪽) 서비스 patcher에서 링을 받고 소멸 때 놓는다. 링이 없으면 Read는 무음, Write는
// 버린다.
namespace rocks::soundgraph::nodes {

namespace {

inline constexpr LogCategory LogSoundGraphSignalBus{"SoundGraphSignalBus"};
constexpr uint32 BusSlotSetting = 1;
constexpr StringView OutNames[] = {"Out 0", "Out 1", "Out 2", "Out 3",
                                   "Out 4", "Out 5", "Out 6", "Out 7"};
constexpr StringView InNames[] = {"In 0", "In 1", "In 2", "In 3", "In 4", "In 5", "In 6", "In 7"};

bool IsBusChannelCount(int32 channels) noexcept {
    return channels == 1 || channels == 2 || channels == 4 || channels == 6 || channels == 8;
}

struct PatchResource {
    SoundGraphSignalPatcher* patcher = nullptr;
    audio::AudioSignalPatchRing* ring = nullptr;
};

// Read의 마지막 표본이다(모자란 블록의 fade 시작값).
struct ReadState {
    float last[audio::MaxSignalBusChannels] = {};
};

Result<void> DescribeRead(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!IsBusChannelCount(settings.ints[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 channel = 0; channel < settings.ints[0]; ++channel) {
        layout.AddOutput(OutNames[channel], SoundPinType::Audio);
    }

    return Result<void>::Success();
}

Result<void> DescribeWrite(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (!IsBusChannelCount(settings.ints[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 channel = 0; channel < settings.ints[0]; ++channel) {
        layout.AddInput(InNames[channel], SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize PatchResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(PatchResource);
}

// 링을 받는다(서비스·patcher·칸이 없으면 링 없음). 못 받으면 Warning 뒤 링 없음이다(조용한 무음이
// 아니다 — 원인은 patcher도 Warning으로 남긴다).
Result<void> CreatePatch(void* resource, const SoundNodeSettings& settings,
                         const SoundNodeEnvironment& environment,
                         audio::AudioSignalPatchDirection direction) noexcept {
    PatchResource& patch = *ConstructAt<PatchResource>(resource);
    const int32 slot = settings.ints[BusSlotSetting];
    if (slot < 0 || environment.services == nullptr || !environment.services->patcher) {
        return Result<void>::Success();
    }

    SoundGraphSignalPatcher* patcher = environment.services->patcher.Get();
    auto ring = patcher->Acquire(static_cast<uint32>(slot), direction,
                                 static_cast<uint32>(settings.ints[0]));
    if (!ring) {
        if (ring.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Warning(LogSoundGraphSignalBus,
                     "Sound graph signal bus node {Node} has no patch ({Error}); it reads silence "
                     "or drops its input",
                     environment.node, ErrorCodeName(ring.Error()));
        return Result<void>::Success();
    }

    patch.patcher = patcher;
    patch.ring = ring.Value();
    return Result<void>::Success();
}

Result<void> CreateReadPatch(void* resource, const SoundNodeSettings& settings,
                             const SoundNodeEnvironment& environment, Allocator&) noexcept {
    return CreatePatch(resource, settings, environment, audio::AudioSignalPatchDirection::Read);
}

Result<void> CreateWritePatch(void* resource, const SoundNodeSettings& settings,
                              const SoundNodeEnvironment& environment, Allocator&) noexcept {
    return CreatePatch(resource, settings, environment, audio::AudioSignalPatchDirection::Write);
}

void DestroyPatch(void* resource) noexcept {
    PatchResource& patch = *static_cast<PatchResource*>(resource);
    if (patch.ring != nullptr) {
        patch.patcher->Release(patch.ring);
    }

    patch.~PatchResource();
}

usize ReadStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(ReadState) + sizeof(audio::AudioSignalPatchRing*);
}

void InitRead(void* state, const SoundNodeSettings&,
              const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<ReadState>(state);
    audio::AudioSignalPatchRing* ring =
        environment.resource != nullptr ? static_cast<PatchResource*>(environment.resource)->ring
                                        : nullptr;
    *reinterpret_cast<audio::AudioSignalPatchRing**>(static_cast<uint8*>(state) +
                                                     sizeof(ReadState)) = ring;
}

// 블록만큼 꺼낸다. 모자라면 남은 부분을 마지막 표본에서 0으로 선형 fade 하고 underruns를 센다.
void ExecuteRead(void* state, const SoundNodeContext& context) noexcept {
    ReadState& read = *static_cast<ReadState*>(state);
    audio::AudioSignalPatchRing* ring = *reinterpret_cast<audio::AudioSignalPatchRing**>(
        static_cast<uint8*>(state) + sizeof(ReadState));
    const auto channels = static_cast<uint32>(context.settings->ints[0]);
    float* outputs[audio::MaxSignalBusChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        outputs[channel] = context.AudioOut(channel);
    }

    const uint32 frames = context.frames;
    const uint32 got = ring != nullptr ? ring->Read(outputs, channels, frames) : 0;
    if (ring != nullptr && got < frames) {
        ring->NoteUnderrun();
    }

    const uint32 missing = frames - got;
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* samples = outputs[channel];
        const float start = got != 0 ? samples[got - 1] : read.last[channel];
        for (uint32 frame = 0; frame < missing; ++frame) {
            samples[got + frame] =
                ring != nullptr
                    ? start * (1.0f - static_cast<float>(frame + 1) / static_cast<float>(missing))
                    : 0.0f;
        }

        read.last[channel] = frames != 0 ? samples[frames - 1] : read.last[channel];
    }
}

usize WriteStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(audio::AudioSignalPatchRing*);
}

void InitWrite(void* state, const SoundNodeSettings&,
               const SoundNodeEnvironment& environment) noexcept {
    *static_cast<audio::AudioSignalPatchRing**>(state) =
        environment.resource != nullptr ? static_cast<PatchResource*>(environment.resource)->ring
                                        : nullptr;
}

// 블록을 넣는다(자리가 없으면 링이 버리고 dropped를 센다).
void ExecuteWrite(void* state, const SoundNodeContext& context) noexcept {
    audio::AudioSignalPatchRing* ring = *static_cast<audio::AudioSignalPatchRing**>(state);
    if (ring == nullptr) {
        return;
    }

    const auto channels = static_cast<uint32>(context.settings->ints[0]);
    const float* inputs[audio::MaxSignalBusChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        inputs[channel] = context.AudioIn(channel);
    }

    (void)ring->Write(inputs, channels, context.frames);
}

} // namespace

const SoundNodeType SignalBusReadNode{
    "Sound.SignalBusRead", 1,       &DescribeRead, &ReadStateBytes,     &InitRead,
    &ExecuteRead,          nullptr, nullptr,       &PatchResourceBytes, &CreateReadPatch,
    &DestroyPatch};

const SoundNodeType SignalBusWriteNode{
    "Sound.SignalBusWrite", 1,       &DescribeWrite, &WriteStateBytes,    &InitWrite,
    &ExecuteWrite,          nullptr, nullptr,        &PatchResourceBytes, &CreateWritePatch,
    &DestroyPatch};

} // namespace rocks::soundgraph::nodes
