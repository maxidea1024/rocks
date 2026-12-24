#include <Audio/AudioLog.h>
#include <Audio/AudioOutputDevice.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>

// 앱이 뒤로 간 동안의 장치 멈춤이다(Docs/Design/AudioSystem 3.62.5절 — UE
// IAudioMixerPlatformInterface::SuspendContext·ResumeContext 대응).
namespace rocks::audio {

namespace {

using platform::MemoryOrder;

constexpr uint64 SuspendNanosecondsPerMillisecond = 1000000;

} // namespace

bool AudioOutputDevice::Suspend(uint32 waitMs) noexcept {
    // 닫은 장치에는 멈출 것이 없다.
    if (suspended_ || !started_) {
        return true;
    }

    suspended_ = true;
    if (options_.renderMode == AudioRenderMode::Manual || !StartSwapThread()) {
        // 작업 스레드가 없으면 진행 중인 교체도 없다.
        RunSuspend();
        return true;
    }

    // 요청마다 번호를 매긴다. 시간을 넘긴 앞 요청의 끝난 알림이 이제 올 수 있어, 이 요청의 번호가
    // 끝날 때까지 본다. 0은 "요청 없음"이다.
    if (++suspendSerial_ == 0) {
        ++suspendSerial_;
    }

    const uint64 deadline = platform::MonotonicNanoseconds() +
                            static_cast<uint64>(waitMs) * SuspendNanosecondsPerMillisecond;
    suspendPending_.Store<MemoryOrder::Release>(suspendSerial_);
    (void)swapWake_.Release();
    for (;;) {
        suspendDone_.Reset();
        if (suspendFinished_.Load<MemoryOrder::Acquire>() == suspendSerial_) {
            return true;
        }

        const uint64 now = platform::MonotonicNanoseconds();
        if (now >= deadline) {
            return false;
        }

        const uint64 left = deadline - now + SuspendNanosecondsPerMillisecond - 1;
        (void)suspendDone_.Wait(static_cast<uint32>(left / SuspendNanosecondsPerMillisecond));
    }
}

void AudioOutputDevice::Resume() noexcept {
    if (!suspended_) {
        return;
    }

    suspended_ = false;
    if (suspendPending_.Exchange<MemoryOrder::AcquireRelease>(0) != 0) {
        // 작업 스레드가 아직 멈추지 않았다(앞 교체가 오래 걸렸다). 장치는 그대로 돈다.
        return;
    }

    // 멈춤은 앞 교체가 끝난 뒤에 돌았으므로 그 결과를 먼저 거둔다.
    (void)PollSwap();
    swapTarget_ = AudioDeviceId{};
    swapReason_ = AudioDeviceSwapReason::Resumed;
    swapStartNanoseconds_ = platform::MonotonicNanoseconds();
    swapInfo_ = info_;
    resuming_ = true;
    swapState_.Store<MemoryOrder::Release>(SwapRunning);
    if (!swapThreadStarted_) {
        RunResume();
        return;
    }

    (void)swapWake_.Release();
}

void AudioOutputDevice::RunSuspend() noexcept {
    if (active_ == nullptr) {
        return;
    }

    if (auto stopped = active_->Stop(); !stopped) {
        // backend는 실패해도 콜백을 더 부르지 않는다. OS 스트림만 돌 수 있다.
        Log::Warning(LogAudio, "Audio output did not stop cleanly for the background ({Error})",
                     ErrorCodeName(stopped.Error()));
    }

    render_.SetOutputPaused(true);
}

void AudioOutputDevice::RunResume() noexcept {
    render_.SetOutputPaused(false);
    if (active_ != nullptr) {
        auto started = active_->Start();
        if (started || !backend_) {
            if (!started) {
                Log::Error(LogAudio, "The Null audio output did not restart ({Error})",
                           ErrorCodeName(started.Error()));
            }

            swapState_.Store<MemoryOrder::Release>(SwapSucceeded);
            return;
        }

        Log::Info(LogAudio, "Audio output did not restart ({Error}); opening the default device",
                  ErrorCodeName(started.Error()));
    } else if (!backend_) {
        swapState_.Store<MemoryOrder::Release>(SwapSucceeded);
        return;
    }

    // 고른 장치가 사라졌을 수 있으므로 기본 장치로 연다(잃은 장치와 같은 정책).
    swapInfo_.device = swapTarget_;
    RunSwap();
}

} // namespace rocks::audio
