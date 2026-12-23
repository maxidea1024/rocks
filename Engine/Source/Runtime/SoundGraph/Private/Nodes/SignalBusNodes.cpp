#include "NodeTakeover.h"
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

// Read 상태다. last는 마지막 표본(모자란 블록의 fade 시작값)이고, scratch(채널 × 블록)가 뒤따른다.
struct ReadState {
    float last[audio::MaxSignalBusChannels] = {};
    audio::AudioSignalPatchRing* ring = nullptr;
    NodeTakeover takeover;
};

struct WriteState {
    audio::AudioSignalPatchRing* ring = nullptr;
    NodeTakeover takeover;
};

usize PatchScratchBytes(const SoundNodeSettings& settings) noexcept {
    return static_cast<usize>(settings.ints[0]) * SoundGraphBlockFrames * sizeof(float);
}

audio::AudioSignalPatchRing* PatchRing(void* resource) noexcept {
    return resource != nullptr ? static_cast<PatchResource*>(resource)->ring : nullptr;
}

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

usize ReadStateBytes(const SoundNodeSettings& settings, const SoundNodeEnvironment&) noexcept {
    return sizeof(ReadState) + PatchScratchBytes(settings);
}

void InitRead(void* state, const SoundNodeSettings&,
              const SoundNodeEnvironment& environment) noexcept {
    ConstructAt<ReadState>(state)->ring = PatchRing(environment.resource);
}

// 링을 맞바꾼다(3.60b절). 새 노드가 옛 링을 이어 쓰고, 옛 인스턴스는 놓일 때 새 링을 놓는다. 링을
// 놓으려면 만든 patcher가 살아 있어야 하므로 옛 patcher를 쥔다.
void SwapPatches(const SoundNodeCarry& carry) noexcept {
    if (carry.toResource == nullptr || carry.fromResource == nullptr) {
        return;
    }

    PatchResource& to = *static_cast<PatchResource*>(carry.toResource);
    PatchResource& from = *static_cast<PatchResource*>(carry.fromResource);
    const PatchResource previous = from;
    from = to;
    to = previous;
    carry.HoldPatcher(to.patcher);
}

void CarryRead(SoundNodeCarry& carry) noexcept {
    ReadState& to = carry.To<ReadState>();
    ReadState& from = carry.From<ReadState>();
    platform::MemoryCopy(to.last, from.last, sizeof(to.last));
    if (from.ring == nullptr) {
        // 옛 쪽에 링이 없었으면 새 링으로 시작한다.
        return;
    }

    SwapPatches(carry);
    to.ring = from.ring;
    from.ring = nullptr;
    LinkNodeTakeover(to.takeover, from.takeover, reinterpret_cast<uint8*>(&to + 1));
}

// 블록만큼 꺼낸다. 모자라면 남은 부분을 마지막 표본에서 0으로 선형 fade 하고 underruns를 센다.
void ExecuteRead(void* state, const SoundNodeContext& context) noexcept {
    ReadState& read = *static_cast<ReadState*>(state);
    audio::AudioSignalPatchRing* ring = read.ring;
    const auto channels = static_cast<uint32>(context.settings->ints[0]);
    float* outputs[audio::MaxSignalBusChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        outputs[channel] = context.AudioOut(channel);
    }

    // 링을 넘긴 옛 노드는 새 노드가 이 블록에 낸 표본을 그대로 낸다(3.60b절).
    if (read.takeover.Follows(context)) {
        const auto* samples = reinterpret_cast<const float*>(read.takeover.next->scratch);
        for (uint32 channel = 0; channel < channels; ++channel) {
            platform::MemoryCopy(outputs[channel], samples + channel * SoundGraphBlockFrames,
                                 context.frames * sizeof(float));
        }

        return;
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
        if (read.takeover.Leads(context)) {
            auto* scratch = reinterpret_cast<float*>(read.takeover.scratch);
            platform::MemoryCopy(scratch + channel * SoundGraphBlockFrames, samples,
                                 frames * sizeof(float));
        }
    }
}

usize WriteStateBytes(const SoundNodeSettings& settings, const SoundNodeEnvironment&) noexcept {
    return sizeof(WriteState) + PatchScratchBytes(settings);
}

void InitWrite(void* state, const SoundNodeSettings&,
               const SoundNodeEnvironment& environment) noexcept {
    ConstructAt<WriteState>(state)->ring = PatchRing(environment.resource);
}

void CarryWrite(SoundNodeCarry& carry) noexcept {
    WriteState& to = carry.To<WriteState>();
    WriteState& from = carry.From<WriteState>();
    if (from.ring == nullptr) {
        return;
    }

    // 페이드 동안 옛 노드가 두 입력을 섞어 쓰므로 옛 상태도 링 주소를 그대로 둔다.
    SwapPatches(carry);
    to.ring = from.ring;
    LinkNodeTakeover(to.takeover, from.takeover, reinterpret_cast<uint8*>(&to + 1));
}

// 블록을 넣는다(자리가 없으면 링이 버리고 dropped를 센다). 교체 페이드 동안(3.60b절): 링을 이은
// 새 노드는 입력을 scratch에 두고, 뒤에 도는 옛 노드가 둘을 섞어 한 번 넣는다. 짝이 없는 노드는
// 자기 링에 페이드 이득을 곱해 넣는다.
void ExecuteWrite(void* state, const SoundNodeContext& context) noexcept {
    WriteState& write = *static_cast<WriteState*>(state);
    if (write.ring == nullptr) {
        return;
    }

    const auto channels = static_cast<uint32>(context.settings->ints[0]);
    const float* inputs[audio::MaxSignalBusChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        inputs[channel] = context.AudioIn(channel);
    }

    if (!context.fade.IsActive()) {
        (void)write.ring->Write(inputs, channels, context.frames);
        return;
    }

    auto* scratch = reinterpret_cast<float*>(static_cast<uint8*>(state) + sizeof(WriteState));
    const bool leads = write.takeover.Leads(context);
    const auto* incoming = write.takeover.Follows(context)
                               ? reinterpret_cast<const float*>(write.takeover.next->scratch)
                               : nullptr;
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* target = scratch + channel * SoundGraphBlockFrames;
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            const float gain = context.fade.IncomingGain(frame);
            const float own = leads ? 1.0f : (context.fade.retiring ? 1.0f - gain : gain);
            const float other = incoming != nullptr
                                    ? incoming[channel * SoundGraphBlockFrames + frame] * gain
                                    : 0.0f;
            target[frame] = inputs[channel][frame] * own + other;
        }

        inputs[channel] = target;
    }

    if (!leads) {
        (void)write.ring->Write(inputs, channels, context.frames);
    }
}

} // namespace

const SoundNodeType SignalBusReadNode{"Sound.SignalBusRead",
                                      1,
                                      &DescribeRead,
                                      &ReadStateBytes,
                                      &InitRead,
                                      &ExecuteRead,
                                      &CarryRead,
                                      nullptr,
                                      nullptr,
                                      &PatchResourceBytes,
                                      &CreateReadPatch,
                                      &DestroyPatch};

const SoundNodeType SignalBusWriteNode{"Sound.SignalBusWrite",
                                       1,
                                       &DescribeWrite,
                                       &WriteStateBytes,
                                       &InitWrite,
                                       &ExecuteWrite,
                                       &CarryWrite,
                                       nullptr,
                                       nullptr,
                                       &PatchResourceBytes,
                                       &CreateWritePatch,
                                       &DestroyPatch};

} // namespace rocks::soundgraph::nodes
