#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Platform/Clock.h>

// 앱이 뒤로 간 동안의 멈춤이다(Docs/Design/AudioSystem 3.62.5절).
namespace rocks {

namespace {

// OS가 뒤로 간 앱을 얼리기 전에 장치가 멈추기를 기다리는 상한이다.
constexpr uint32 SuspendWaitMs = 500;

} // namespace

void AudioEngineSubsystem::OnAppLifecycleEvent(Engine& engine,
                                               platform::AppLifecycleEvent event) noexcept {
    (void)engine;
    if (event == platform::AppLifecycleEvent::EnteredBackground) {
        SetSuspended(true);
    } else if (event == platform::AppLifecycleEvent::EnteredForeground) {
        SetSuspended(false);
    }
}

void AudioEngineSubsystem::SetSuspended(bool suspended) noexcept {
    if (suspended_ == suspended || drained_) {
        return;
    }

    suspended_ = suspended;
    (suspended ? suspendedAtNanoseconds_ : resumedAtNanoseconds_) =
        platform::MonotonicNanoseconds();
    for (const WeakPtr<audio::AudioCaptureStream>& weak : captures_) {
        if (SharedPtr<audio::AudioCaptureStream> stream = weak.Lock()) {
            stream->SetSuspended(suspended);
        }
    }

    if (device_ == nullptr) {
        return;
    }

    if (!suspended) {
        device_->Resume();
        Log::Info(LogEngineAudio, "Audio output resumed");
    } else if (device_->Suspend(SuspendWaitMs)) {
        Log::Info(LogEngineAudio, "Audio output suspended in the background");
    } else {
        Log::Warning(LogEngineAudio, "Audio output is still stopping after {Ms} ms", SuspendWaitMs);
    }
}

uint64 AudioEngineSubsystem::SoundNanosecondsSince(uint64 since) const noexcept {
    uint64 now = suspended_ ? suspendedAtNanoseconds_ : platform::MonotonicNanoseconds();
    if (!suspended_ && since < resumedAtNanoseconds_) {
        // since가 멈춘 동안이면 그 뒤 부분만 뺀다(멈추기 직전에 낸 스냅숏이 늦게 온 때).
        now -= resumedAtNanoseconds_ -
               (since > suspendedAtNanoseconds_ ? since : suspendedAtNanoseconds_);
    }

    return now > since ? now - since : 0;
}

} // namespace rocks
