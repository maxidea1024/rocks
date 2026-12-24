#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioEngineSubsystem.h>

// 엔진 마이크 입력(Docs/Design/AudioSystem 3.57.45.6절): 권한·열기·묶음마다 Update·종료 Shutdown·
// 콘솔 audio.inputs 설명이다.
namespace rocks {

audio::AudioCapturePermission AudioEngineSubsystem::MicrophonePermission() const noexcept {
    if (captureRegistry_ == nullptr || !captureRegistry_->Permission().IsValid()) {
        return audio::AudioCapturePermission::NotDetermined;
    }

    return captureRegistry_->Permission().Query();
}

Result<void> AudioEngineSubsystem::RequestMicrophonePermission() noexcept {
    if (captureRegistry_ == nullptr || !captureRegistry_->Permission().IsValid()) {
        Log::Warning(LogEngineAudio,
                     "Microphone permission was not requested: no audio capture backend");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto requested = captureRegistry_->Permission().Request();
    if (!requested) {
        Log::Warning(LogEngineAudio, "Microphone permission request failed ({Error})",
                     ErrorCodeName(requested.Error()));
    }

    return requested;
}

Result<SharedPtr<audio::AudioCaptureStream>>
AudioEngineSubsystem::OpenCapture(const audio::AudioCaptureRequest& request,
                                  const audio::AudioCaptureOptions& options) noexcept {
    using Made = Result<SharedPtr<audio::AudioCaptureStream>>;
    if (captureRegistry_ == nullptr || !captureRegistry_->Factory()) {
        Log::Warning(LogEngineAudio,
                     "Audio capture was not opened: no audio capture backend is registered "
                     "(dedicated server or no backend module)");
        return Made::Failure(ErrorCode::Unsupported);
    }

    // 닫힌 stream 자리를 먼저 비운다.
    UpdateCaptures();
    if (captures_.Size() >= MaxCaptureStreams) {
        Log::Warning(LogEngineAudio, "Audio capture was not opened: {Count} captures are open",
                     static_cast<uint32>(captures_.Size()));
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto backend = captureRegistry_->Factory().Create(allocator_);
    if (!backend) {
        Log::Warning(LogEngineAudio, "Audio capture backend could not be created ({Error})",
                     ErrorCodeName(backend.Error()));
        return Made::Failure(backend.Error());
    }

    auto opened = audio::AudioCaptureStream::TryOpen(
        request, Move(backend.Value()), captureRegistry_->Permission(), options, allocator_);
    if (!opened) {
        return opened;
    }

    if (!captures_.TryPushBack(WeakPtr<audio::AudioCaptureStream>(opened.Value()))) {
        opened.Value()->Shutdown();
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    opened.Value()->SetSuspended(suspended_);

    Log::Info(LogEngineAudio, "Audio capture opened: {Backend} {Channels} ch {Rate} Hz",
              opened.Value()->BackendName(), opened.Value()->Format().channels,
              opened.Value()->Format().sampleRate);
    return opened;
}

void AudioEngineSubsystem::UpdateCaptures() noexcept {
    usize index = 0;
    while (index < captures_.Size()) {
        SharedPtr<audio::AudioCaptureStream> stream = captures_[index].Lock();
        if (!stream || stream->State() == audio::AudioCaptureState::Closed) {
            (void)captures_.TryRemoveAt(index, 1);
            continue;
        }

        (void)stream->Update();
        ++index;
    }
}

void AudioEngineSubsystem::ShutdownCaptures() noexcept {
    for (const WeakPtr<audio::AudioCaptureStream>& weak : captures_) {
        if (SharedPtr<audio::AudioCaptureStream> stream = weak.Lock()) {
            stream->Shutdown();
        }
    }

    captures_.Clear();
}

Result<void> AudioEngineSubsystem::DescribeCaptures(StringBuilderBase& out) const noexcept {
    const char* backend = "none";
    if (captureRegistry_ != nullptr && captureRegistry_->Factory()) {
        backend = "registered";
    }

    (void)out.TryAppendFormat("capture backend={} permission={} streams={}\n", backend,
                              audio::AudioCapturePermissionName(MicrophonePermission()),
                              static_cast<uint32>(captures_.Size()));
    uint32 number = 0;
    for (const WeakPtr<audio::AudioCaptureStream>& weak : captures_) {
        SharedPtr<audio::AudioCaptureStream> stream = weak.Lock();
        if (!stream) {
            continue;
        }

        const audio::AudioCaptureFormat& format = stream->Format();
        const audio::AudioCaptureStats stats = stream->Stats();
        (void)out.TryAppendFormat(
            "[{}] {} state={} {}ch {}Hz callback={} jitter={} capacity={} buffered={} "
            "captured={} overrun={} idleDropped={} underrun={} driftDiscard={} nonFinite={} "
            "maxCallback={}\n",
            number, stream->BackendName(), audio::AudioCaptureStateName(stream->State()),
            format.channels, format.sampleRate, format.callbackFrames, stream->JitterFrames(),
            stream->CapacityFrames(), stats.bufferedFrames, stats.capturedFrames,
            stats.overrunFrames, stats.idleDroppedFrames, stats.underrunFrames,
            stats.driftDiscardFrames, stats.nonFiniteSamples, stats.maxCallbackFrames);
        ++number;
    }

    return Result<void>::Success();
}

} // namespace rocks
