#include "AudioDeviceContext.h"
#include "ControlBatch.h"
#include "SignalBusListening.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/SignalBusListener.h>
#include <Platform/Atomics.h>

// 신호 버스와 최종 출력 듣기다(Docs/Design/AudioSystem 3.60c.6·3.61.5절): 게임 쪽 손잡이와 API,
// 제어 쪽 장부다.
namespace rocks {

using engine_audio_detail::SignalBusListening;
using platform::MemoryOrder;

namespace {

inline constexpr LogCategory LogSignalBusListener{"SignalBusListener"};

} // namespace

SignalBusListener::SignalBusListener() noexcept = default;

SignalBusListener::SignalBusListener(SharedPtr<SignalBusListening>&& listening) noexcept
    : listening_(Move(listening)) {
}

SignalBusListener::~SignalBusListener() noexcept {
    Close();
}

SignalBusListener::SignalBusListener(SignalBusListener&& other) noexcept
    : listening_(Move(other.listening_)) {
}

SignalBusListener& SignalBusListener::operator=(SignalBusListener&& other) noexcept {
    if (this != &other) {
        Close();
        listening_ = Move(other.listening_);
    }

    return *this;
}

void SignalBusListener::Close() noexcept {
    if (listening_) {
        platform::AtomicStore<MemoryOrder::Release>(&listening_->closed, 1u);
        listening_.Reset();
    }
}

bool SignalBusListener::HasFailed() const noexcept {
    return listening_ && platform::AtomicLoad<MemoryOrder::Acquire>(&listening_->failed) != 0;
}

uint32 SignalBusListener::Channels() const noexcept {
    return listening_ ? listening_->ring->Channels() : 0;
}

uint32 SignalBusListener::SampleRate() const noexcept {
    return listening_ ? listening_->sampleRate : 0;
}

uint32 SignalBusListener::AvailableFrames() const noexcept {
    return listening_ ? listening_->ring->AvailableFrames() : 0;
}

uint32 SignalBusListener::Read(float* const* targets, uint32 targetChannels,
                               uint32 frames) noexcept {
    return listening_ ? listening_->ring->Read(targets, targetChannels, frames) : 0;
}

uint64 SignalBusListener::DroppedBlocks() const noexcept {
    return listening_ ? listening_->ring->Dropped() : 0;
}

Result<SignalBusListener> AudioEngineSubsystem::ListenSignalBus(const SignalBusTarget& bus,
                                                                uint32 capacityFrames) noexcept {
    if (!bus.IsValid() || !IsSignalBusChannelCount(bus.channels)) {
        return Result<SignalBusListener>::Failure(ErrorCode::InvalidArgument);
    }

    return Listen(&bus, bus.channels, capacityFrames);
}

Result<SignalBusListener> AudioEngineSubsystem::ListenOutput(uint32 capacityFrames) noexcept {
    if (device_ == nullptr) {
        return Result<SignalBusListener>::Failure(ErrorCode::NotReady);
    }

    return Listen(nullptr, device_->Mixer().OutputChannelCount(), capacityFrames);
}

Result<SignalBusListener> AudioEngineSubsystem::Listen(const SignalBusTarget* bus, uint32 channels,
                                                       uint32 capacityFrames) noexcept {
    using Listened = Result<SignalBusListener>;
    if (control_ == nullptr || device_ == nullptr || drained_ || current_ == nullptr) {
        return Listened::Failure(ErrorCode::NotReady);
    }

    const audio::AudioMixerConfig& mixer = device_->Mixer().Config();
    if (capacityFrames < mixer.blockFrames) {
        return Listened::Failure(ErrorCode::InvalidArgument);
    }

    auto ring = audio::AudioSignalPatchRing::TryCreate(allocator_, channels, capacityFrames);
    if (!ring) {
        return Listened::Failure(ring.Error());
    }

    auto made = SharedPtr<SignalBusListening>::TryMake(allocator_);
    if (!made) {
        return Listened::Failure(made.Error());
    }

    made.Value()->ring = Move(ring.Value());
    made.Value()->sampleRate = mixer.sampleRate;
    ControlCommand command;
    command.type = ControlCommandType::ListenOutput;
    if (bus != nullptr) {
        command.type = ControlCommandType::ListenSignalBus;
        command.signalBus = *bus;
    }

    command.signalListening = made.Value();
    if (!current_->commands.TryPushBack(Move(command))) {
        return Listened::Failure(ErrorCode::OutOfMemory);
    }

    return Listened::Success(SignalBusListener(Move(made.Value())));
}

void AudioDeviceContext::ApplyListen(const ControlCommand& command) noexcept {
    SignalBusListening& listening = *command.signalListening;
    const bool output = command.type == ControlCommandType::ListenOutput;
    // 명령이 오기 전에 놓은 듣기다.
    if (platform::AtomicLoad<MemoryOrder::Acquire>(&listening.closed) != 0) {
        return;
    }

    usize slot = 0;
    while (slot < signalListeners_.Size() && signalListeners_[slot].listening) {
        ++slot;
    }

    SignalPatchRef patch;
    Result<void> opened = Result<void>::Success();
    if (slot == signalListeners_.Size() && !signalListeners_.TryPushBack(SignalListenerEntry{})) {
        opened = Result<void>::Failure(ErrorCode::OutOfMemory);
    } else if (output) {
        opened = OpenOutputPatch(listening.ring.Get(), patch);
    } else {
        opened = OpenSignalPatch(command.signalBus, audio::AudioSignalPatchDirection::Read,
                                 listening.ring.Get(), patch);
    }

    if (!opened) {
        if (output) {
            Log::Warning(LogSignalBusListener,
                         "The audio output could not be listened to ({Error})",
                         ErrorCodeName(opened.Error()));
        } else {
            Log::Warning(LogSignalBusListener,
                         "Signal bus {Key} could not be listened to ({Error})",
                         command.signalBus.key, ErrorCodeName(opened.Error()));
        }

        platform::AtomicStore<MemoryOrder::Release>(&listening.failed, 1u);
        return;
    }

    signalListeners_[slot].listening = command.signalListening;
    signalListeners_[slot].patch = patch;
}

void AudioDeviceContext::CollectSignalListeners() noexcept {
    const uint64 now = mixer_.CompletedMixFrame();
    for (SignalListenerEntry& entry : signalListeners_) {
        if (!entry.listening ||
            platform::AtomicLoad<MemoryOrder::Acquire>(&entry.listening->closed) == 0) {
            continue;
        }

        if (entry.patch.IsOpen()) {
            // 믹서 RT가 링을 그만 볼 때까지 쥔다.
            entry.freeAfter = CloseSignalPatch(entry.patch);
        } else if (now >= entry.freeAfter) {
            entry = SignalListenerEntry{};
        }
    }
}

} // namespace rocks
