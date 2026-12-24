#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// SoundGraph 신호 버스 Read·Write의 엔진 쪽이다(Docs/Design/AudioSystem 3.57.44절 f7d). 재생(교체면
// 교체 재생)마다 그 버스 표의 patcher를 서비스에 넣는다. patcher는 노드 생성 때 버스 칸 참조·링·
// 믹서 patch를 잡고, 노드 소멸 때 patch·참조를 놓고 링을 두 믹서 블록 뒤 놓는 목록에 넣는다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioGraphSignalBuses{"AudioGraphSignalBuses"};
// 링 용량의 믹서 블록 수다(그래프 블록 하나를 더한다 — 생성기 FIFO가 믹서보다 앞서 돌아도 넘치지
// 않게).
inline constexpr uint32 GraphPatchRingMixBlocks = 4;
// Read 링에 미리 넣는 무음의 그래프 블록 수다(지연 — 생성기가 믹서보다 먼저 꺼내도 모자라지 않게).
inline constexpr uint32 GraphPatchReadPrefillBlocks = 2;
// 믹서가 patch를 놓지 못했을 때(계약 위반) 링을 놓기 전에 기다리는 믹서 블록 수다.
inline constexpr uint64 GraphPatchFallbackBlocks = 2;

} // namespace

// 재생 하나의 patcher다. 버스 칸 번호를 재생 스냅숏의 버스 표로 풀어 장치 문맥에 넘긴다. 장치
// 문맥이 사라졌으면(종료) 잡지 않고, 놓을 링은 장치 문맥이 이미 놓았다.
class GraphSignalPatcher final : public soundgraph::SoundGraphSignalPatcher {
public:
    GraphSignalPatcher(SharedPtr<GraphSignalHub> hub,
                       SharedPtr<const SoundGeneratorSignalBuses> buses) noexcept
        : hub_(Move(hub)), buses_(Move(buses)) {
    }

    Result<audio::AudioSignalPatchRing*> Acquire(uint32 busSlot,
                                                 audio::AudioSignalPatchDirection direction,
                                                 uint32 channels) noexcept override {
        using Acquired = Result<audio::AudioSignalPatchRing*>;
        if (hub_->device == nullptr) {
            return Acquired::Failure(ErrorCode::ShuttingDown);
        }

        if (busSlot >= buses_->count) {
            Log::Warning(LogAudioGraphSignalBuses,
                         "Sound graph signal bus slot {Slot} is outside its table ({Count})",
                         busSlot, buses_->count);
            return Acquired::Failure(ErrorCode::InvalidArgument);
        }

        return hub_->device->AcquireGraphPatch(buses_->buses[busSlot], direction, channels);
    }

    void Release(audio::AudioSignalPatchRing* ring) noexcept override {
        if (hub_->device != nullptr) {
            hub_->device->ReleaseGraphPatch(ring);
        }
    }

private:
    SharedPtr<GraphSignalHub> hub_;
    SharedPtr<const SoundGeneratorSignalBuses> buses_;
};

Result<void> AudioDeviceContext::InitializeGraphPatches() noexcept {
    auto hub = SharedPtr<GraphSignalHub>::TryMake(allocator_);
    if (!hub) {
        return Result<void>::Failure(hub.Error());
    }

    hub.Value()->device = this;
    graphSignalHub_ = Move(hub.Value());
    return Result<void>::Success();
}

void AudioDeviceContext::DetachGraphPatches() noexcept {
    if (graphSignalHub_) {
        graphSignalHub_->device = nullptr;
    }
}

Result<SharedPtr<soundgraph::SoundGraphSignalPatcher>>
AudioDeviceContext::MakeGraphPatcher(const SoundPlayable& playable) noexcept {
    using Made = Result<SharedPtr<soundgraph::SoundGraphSignalPatcher>>;
    const SoundGeneratorSignalBuses* buses = playable.generatorSignalBuses.Get();
    if (buses == nullptr || buses->count == 0 || !graphSignalHub_) {
        return Made::Success(SharedPtr<soundgraph::SoundGraphSignalPatcher>{});
    }

    auto made = SharedPtr<GraphSignalPatcher>::TryMake(allocator_, graphSignalHub_,
                                                       playable.generatorSignalBuses);
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<soundgraph::SoundGraphSignalPatcher>(Move(made.Value())));
}

Result<void> AudioDeviceContext::OpenSignalPatch(const SignalBusTarget& target,
                                                 audio::AudioSignalPatchDirection direction,
                                                 audio::AudioSignalPatchRing* ring,
                                                 SignalPatchRef& patch) noexcept {
    // 버스 칸이 없으면 AcquireSignalBusEntry가 이미 Dropped·Warning을 남겼다.
    const uint32 bus = AcquireSignalBusEntry(target);
    if (bus == NoSignalBus) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    audio::AudioSignalPatchDesc desc;
    desc.bus = signalBuses_[bus].handle;
    desc.direction = direction;
    desc.ring = ring;
    auto acquired = mixer_.AcquireSignalPatch(desc);
    if (!acquired) {
        ReleaseSignalBusEntry(bus);
        ++signalPatchRejected_;
        return Result<void>::Failure(acquired.Error());
    }

    patch.patch = acquired.Value();
    patch.bus = bus;
    return Result<void>::Success();
}

Result<void> AudioDeviceContext::OpenOutputPatch(audio::AudioSignalPatchRing* ring,
                                                 SignalPatchRef& patch) noexcept {
    audio::AudioSignalPatchDesc desc;
    desc.direction = audio::AudioSignalPatchDirection::Output;
    desc.ring = ring;
    auto acquired = mixer_.AcquireSignalPatch(desc);
    if (!acquired) {
        ++signalPatchRejected_;
        return Result<void>::Failure(acquired.Error());
    }

    patch.patch = acquired.Value();
    return Result<void>::Success();
}

uint64 AudioDeviceContext::CloseSignalPatch(SignalPatchRef& patch) noexcept {
    // 믹서가 놓은 뒤 두 블록 동안 RT가 링을 볼 수 있다. 그 frame을 준다.
    auto released = mixer_.ReleaseSignalPatch(patch.patch);
    if (!released) {
        Log::Error(LogAudioGraphSignalBuses, "Signal bus patch release failed ({Error})",
                   ErrorCodeName(released.Error()));
    }

    const uint32 bus = patch.bus;
    patch = SignalPatchRef{};
    ReleaseSignalBusEntry(bus);
    return released ? released.Value()
                    : mixer_.CompletedMixFrame() +
                          GraphPatchFallbackBlocks * mixer_.Config().blockFrames;
}

Result<audio::AudioSignalPatchRing*>
AudioDeviceContext::AcquireGraphPatch(const SignalBusTarget& target,
                                      audio::AudioSignalPatchDirection direction,
                                      uint32 channels) noexcept {
    using Acquired = Result<audio::AudioSignalPatchRing*>;
    if (!target.IsValid()) {
        Log::Warning(LogAudioGraphSignalBuses, "Sound graph signal bus target is not valid");
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 capacity =
        GraphPatchRingMixBlocks * mixer_.Config().blockFrames + soundgraph::SoundGraphBlockFrames;
    auto ring = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, capacity);
    if (!ring) {
        return Acquired::Failure(ring.Error());
    }

    if (direction == audio::AudioSignalPatchDirection::Read) {
        const bool filled = ring.Value()->WriteSilence(GraphPatchReadPrefillBlocks *
                                                       soundgraph::SoundGraphBlockFrames);
        ROCKS_ASSERT(filled);
        (void)filled;
    }

    usize slot = graphPatches_.Size();
    for (usize index = 0; index < graphPatches_.Size(); ++index) {
        if (!graphPatches_[index].ring) {
            slot = index;
            break;
        }
    }

    if (slot == graphPatches_.Size() && !graphPatches_.TryPushBack(GraphPatchEntry{})) {
        return Acquired::Failure(ErrorCode::OutOfMemory);
    }

    GraphPatchEntry& entry = graphPatches_[slot];
    if (auto opened = OpenSignalPatch(target, direction, ring.Value().Get(), entry.patch);
        !opened) {
        Log::Warning(LogAudioGraphSignalBuses,
                     "Sound graph signal bus patch for {Key} could not be acquired ({Error})",
                     target.key, ErrorCodeName(opened.Error()));
        return Acquired::Failure(opened.Error());
    }

    entry.ring = Move(ring.Value());
    entry.live = true;
    entry.reads = direction == audio::AudioSignalPatchDirection::Read;
    entry.freeAfter = 0;
    return Acquired::Success(entry.ring.Get());
}

void AudioDeviceContext::ReleaseGraphPatch(audio::AudioSignalPatchRing* ring) noexcept {
    for (GraphPatchEntry& entry : graphPatches_) {
        if (!entry.live || entry.ring.Get() != ring) {
            continue;
        }

        // 돌려준 frame 뒤에 링을 놓는다.
        entry.freeAfter = CloseSignalPatch(entry.patch);
        entry.live = false;
        return;
    }

    // 받지 않은 링을 놓는 것은 계약 위반이다.
    Log::Error(LogAudioGraphSignalBuses, "Sound graph released a signal bus ring it did not hold");
    ROCKS_ASSERT(false);
}

void AudioDeviceContext::CollectGraphPatches() noexcept {
    const uint64 now = mixer_.CompletedMixFrame();
    for (GraphPatchEntry& entry : graphPatches_) {
        if (!entry.ring || entry.live || now < entry.freeAfter) {
            continue;
        }

        graphBusUnderrunsRetired_ += entry.ring->Underruns();
        graphBusDroppedRetired_ += entry.ring->Dropped();
        entry = GraphPatchEntry{};
    }
}

void AudioDeviceContext::FillGraphPatchStats(AudioControlStats& stats) const noexcept {
    stats.graphBusUnderruns = graphBusUnderrunsRetired_;
    stats.graphBusDropped = graphBusDroppedRetired_;
    stats.graphBusRejected = signalPatchRejected_;
    for (const SignalListenerEntry& entry : signalListeners_) {
        stats.signalBusListeners += entry.listening ? 1u : 0u;
    }

    for (const GraphPatchEntry& entry : graphPatches_) {
        if (!entry.ring) {
            continue;
        }

        stats.graphBusPatches += entry.live ? 1u : 0u;
        stats.graphBusUnderruns += entry.ring->Underruns();
        stats.graphBusDropped += entry.ring->Dropped();
    }
}

} // namespace rocks
