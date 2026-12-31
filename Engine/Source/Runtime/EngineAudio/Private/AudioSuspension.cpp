#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Platform/Clock.h>

// 앱이 뒤로 간 동안의 멈춤과 오디오 포커스다(Docs/Design/AudioSystem 3.62.5, 3.62.6절).
namespace rocks {

namespace {

// OS가 뒤로 간 앱을 얼리기 전에 장치가 멈추기를 기다리는 상한이다.
constexpr uint32 SuspendWaitMs = 500;

} // namespace

void AudioEngineSubsystem::OnAppLifecycleEvent(Engine& engine,
                                               platform::AppLifecycleEvent event) noexcept {
    (void)engine;
    switch (event) {
    case platform::AppLifecycleEvent::EnteredBackground:
        SetSuspended(true);
        // 뒤에 있는 게임이 다른 앱의 소리를 막지 않는다. 돌아온 첫 프레임이 다시 요청한다.
        if (!focus_.keepInBackground) {
            ReleaseAudioFocus();
        }

        // 뒤에 있는 앱은 다시 돌지 못하고 끝날 수 있다.
        FinishControlMixProfileSavesInBackground();
        break;
    case platform::AppLifecycleEvent::EnteredForeground:
        SetSuspended(false);
        break;
    case platform::AppLifecycleEvent::Activated:
        // 영구히 잃은 포커스는 OS가 돌려주지 않으므로 사용자가 돌아온 때 다시 요청한다.
        if (!focusHeld_) {
            focusRequested_ = false;
        }

        break;
    case platform::AppLifecycleEvent::AudioFocusLost:
    case platform::AppLifecycleEvent::AudioFocusLostTransient:
        // 놓기 전에 온 알림이 뒤늦게 도착할 수 있다.
        if (focusRequested_ && focusHeld_) {
            focusHeld_ = false;
            Log::Info(LogEngineAudio, "Another app took audio focus; game sound is silent");
        }

        break;
    case platform::AppLifecycleEvent::AudioFocusGained:
        // iOS 인터럽션은 장치도 가져간다. 다음 재시도까지 기다리지 않고 연다.
        retryDeviceNow_ = true;
        if (!focusHeld_) {
            focusHeld_ = true;
            Log::Info(LogEngineAudio, "Audio focus is back");
        }

        break;
    // Duck은 OS가 스스로 줄인다(Android 8부터).
    case platform::AppLifecycleEvent::AudioFocusDuck:
    case platform::AppLifecycleEvent::Deactivated:
    case platform::AppLifecycleEvent::WillTerminate:
    case platform::AppLifecycleEvent::LowMemory:
        break;
    }
}

void AudioEngineSubsystem::UpdateAudioFocus(Engine& engine) noexcept {
    if (!focus_ || device_ == nullptr || suspended_) {
        return;
    }

    const bool wanted = engine.Settings() != nullptr && !traits_.audioMuted &&
                        engine_audio_detail::InterruptOtherAppsVar.Get() != 0;
    if (!wanted) {
        ReleaseAudioFocus();
    } else if (!focusRequested_) {
        // 잃었다가 다시 요청할 때는 받을 때까지 조용하다.
        focusRequested_ = true;
        focus_.request(focus_.user);
    }
}

void AudioEngineSubsystem::ReleaseAudioFocus() noexcept {
    // 잃은 채 다시 요청하려던 참(Activated)에도 앞 요청이 살아 있다.
    if (focus_ && (focusRequested_ || !focusHeld_)) {
        focus_.release(focus_.user);
    }

    focusRequested_ = false;
    focusHeld_ = true;
}

void AudioEngineSubsystem::LogUnfocusedVolume(Engine& engine) noexcept {
    const float volume =
        engine.Settings() != nullptr ? engine_audio_detail::UnfocusedVolumeVar.Get() : 0.0f;
    const bool changed = !foreground_ && !traits_.audioMuted && volume != 1.0f;
    if (changed == unfocusedVolumeLogged_) {
        return;
    }

    unfocusedVolumeLogged_ = changed;
    if (changed) {
        Log::Info(LogEngineAudio,
                  "Audio output volume is multiplied by {Volume} while the window is not in the "
                  "foreground (audio.unfocused.volume)",
                  volume);
    } else {
        Log::Info(LogEngineAudio, "Audio output volume is back to normal: the window is in the "
                                  "foreground or audio.unfocused.volume is 1");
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
