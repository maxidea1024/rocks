#include "OutputDeviceText.h"

#include <Audio/AudioLog.h>
#include <Audio/AudioOutputDevice.h>
#include <Audio/ChannelMap.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// 장치 교체(Docs/Design/AudioSystem 3.50.8절 AU9b — UE FAudioMixerPlatformSwappable 대응): 믹서·
// AudioRT를 그대로 두고 backend만 바꾼다. 스레드 렌더는 장치 작업 스레드(AudioDevice)가 하고 수동
// 렌더는 요청한 스레드가 그 자리에서 한다.
namespace rocks::audio {

namespace {

using platform::MemoryOrder;

constexpr uint64 SwapNanosecondsPerMillisecond = 1000000;

} // namespace

const char* AudioDeviceSwapReasonName(AudioDeviceSwapReason reason) noexcept {
    switch (reason) {
    case AudioDeviceSwapReason::None:
        return "None";
    case AudioDeviceSwapReason::Requested:
        return "Requested";
    case AudioDeviceSwapReason::DeviceLost:
        return "DeviceLost";
    case AudioDeviceSwapReason::DefaultChanged:
        return "DefaultChanged";
    case AudioDeviceSwapReason::Rerouted:
        return "Rerouted";
    case AudioDeviceSwapReason::Stalled:
        return "Stalled";
    case AudioDeviceSwapReason::Retry:
        return "Retry";
    case AudioDeviceSwapReason::Resumed:
        return "Resumed";
    }

    return "Unknown";
}

Result<void> AudioOutputDevice::RequestSwap(const AudioDeviceId& device,
                                            AudioDeviceSwapReason reason) noexcept {
    if (!backend_ || !mixer_ || suspended_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (swapState_.Load<MemoryOrder::Acquire>() != SwapIdle) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    swapTarget_ = device;
    swapReason_ = reason;
    swapStartNanoseconds_ = platform::MonotonicNanoseconds();
    swapInfo_ = info_;
    swapInfo_.device = device;
    resuming_ = false;
    swapState_.Store<MemoryOrder::Release>(SwapRunning);
    if (options_.renderMode == AudioRenderMode::Manual) {
        RunSwap();
        return Result<void>::Success();
    }

    if (!swapThreadStarted_) {
        if (auto started = StartSwapThread(); !started) {
            swapState_.Store<MemoryOrder::Release>(SwapIdle);
            return started;
        }
    }

    (void)swapWake_.Release();
    return Result<void>::Success();
}

Result<void> AudioOutputDevice::StartSwapThread() noexcept {
    if (swapThreadStarted_) {
        return Result<void>::Success();
    }

    swapStop_.Store<MemoryOrder::Relaxed>(0);
    platform::ThreadOptions threadOptions;
    threadOptions.name = "AudioDevice";
    if (swapThread_.Start(&AudioOutputDevice::SwapThreadMain, this, threadOptions) !=
        platform::ThreadStatus::Success) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    swapThreadStarted_ = true;
    return Result<void>::Success();
}

void AudioOutputDevice::RunOnDeviceThread(void (*call)(void* context) noexcept,
                                          void* context) noexcept {
    if (!swapThreadStarted_) {
        call(context);
        return;
    }

    deviceCall_ = call;
    deviceCallContext_ = context;
    deviceCallDone_.Reset();
    deviceCallPending_.Store<MemoryOrder::Release>(1);
    (void)swapWake_.Release();
    if (deviceCallDone_.Wait() != platform::WaitResult::Signaled) {
        platform::Fatal("Audio device thread call did not complete");
    }
}

AudioDeviceSwapStatus AudioOutputDevice::PollSwap() noexcept {
    const uint32 state = swapState_.Load<MemoryOrder::Acquire>();
    if (state == SwapIdle) {
        return AudioDeviceSwapStatus::Idle;
    }

    if (state == SwapRunning) {
        return AudioDeviceSwapStatus::InProgress;
    }

    // 작업 쪽 결과를 장치 정보로 옮긴다(이 뒤로 작업 쪽은 swapInfo_를 쓰지 않는다).
    info_ = swapInfo_;
    stallSince_ = 0;
    stallLastCheck_ = 0;
    stallSuspected_ = false;
    swapState_.Store<MemoryOrder::Release>(SwapIdle);
    return state == SwapSucceeded ? AudioDeviceSwapStatus::Succeeded
                                  : AudioDeviceSwapStatus::FellBackToNull;
}

bool AudioOutputDevice::IsSwapping() const noexcept {
    return swapState_.Load<MemoryOrder::Acquire>() != SwapIdle;
}

uint32 AudioOutputDevice::PollDeviceEvents() noexcept {
    if (IsSwapping() || suspended_ || active_ == nullptr || info_.usingNull) {
        return 0;
    }

    return active_->PollDeviceEvents();
}

bool AudioOutputDevice::CheckStall(uint64 nowNanoseconds, uint64 stallNanoseconds) noexcept {
    // 스레드 렌더의 실 장치만 본다(수동 렌더·Null·교체 중은 소비가 시험·타이머에 달렸다). 멈춘
    // 장치는 소비하지 않는 것이 맞다.
    if (options_.renderMode != AudioRenderMode::Thread || info_.usingNull || IsSwapping() ||
        suspended_ || active_ == nullptr || stallNanoseconds == 0) {
        stallLastCheck_ = 0;
        return false;
    }

    const uint64 consumed = ring_.CountersSnapshot().consumedFrames;
    const bool gap = stallLastCheck_ == 0 || nowNanoseconds - stallLastCheck_ > stallNanoseconds;
    stallLastCheck_ = nowNanoseconds;
    if (gap || consumed != stallConsumed_) {
        // 처음이거나 확인 사이가 너무 길었거나(디버거 중단·절전 복귀) 소비가 늘었다: 기준을 다시
        // 잡는다.
        stallConsumed_ = consumed;
        stallSince_ = nowNanoseconds;
        stallSuspected_ = false;
        return false;
    }

    if (nowNanoseconds - stallSince_ < stallNanoseconds) {
        return false;
    }

    // 한 번 넘은 뒤 다음 확인에서도 그대로면 멈춤이다(연속 두 번).
    if (!stallSuspected_) {
        stallSuspected_ = true;
        return false;
    }

    stallSuspected_ = false;
    stallSince_ = nowNanoseconds;
    return true;
}

Result<uint32> AudioOutputDevice::EnumerateDevices(Span<AudioDeviceInfo> out) noexcept {
    if (!backend_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    if (IsSwapping()) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    return backend_->EnumerateDevices(out);
}

void AudioOutputDevice::SwapThreadMain(void* context) noexcept {
    auto& device = *static_cast<AudioOutputDevice*>(context);
    for (;;) {
        (void)device.swapWake_.Wait();
        // 교체를 먼저 끝낸다(동기 호출 — 닫기 — 은 진행 중인 교체 뒤에 온다).
        if (device.swapState_.Load<MemoryOrder::Acquire>() == SwapRunning) {
            if (device.resuming_) {
                device.RunResume();
            } else {
                device.RunSwap();
            }
        }

        if (const uint32 serial = device.suspendPending_.Exchange<MemoryOrder::AcquireRelease>(0)) {
            device.RunSuspend();
            device.suspendFinished_.Store<MemoryOrder::Release>(serial);
            device.suspendDone_.Signal();
        }

        if (device.deviceCallPending_.Load<MemoryOrder::Acquire>() != 0) {
            device.deviceCallPending_.Store<MemoryOrder::Relaxed>(0);
            device.deviceCall_(device.deviceCallContext_);
            device.deviceCallDone_.Signal();
        }

        if (device.swapStop_.Load<MemoryOrder::Acquire>() != 0) {
            return;
        }
    }
}

void AudioOutputDevice::StopSwapThread() noexcept {
    if (!swapThreadStarted_) {
        return;
    }

    // 진행 중인 교체는 끝까지 간다(잃은 장치의 stop은 길 수 있다 — 상한은 backend 대기).
    swapStop_.Store<MemoryOrder::Release>(1);
    (void)swapWake_.Release();
    if (swapThread_.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("AudioOutputDevice swap thread join failed");
    }

    swapThreadStarted_ = false;
}

void AudioOutputDevice::RunSwap() noexcept {
    // 옛 backend를 멈추고 닫는다(콜백 종료 장벽 — 이 뒤로 옛 콜백은 링을 읽지 않는다).
    const AudioOutputDeviceInfo previous = swapInfo_;
    if (active_ != nullptr) {
        (void)active_->Stop();
        active_->Close();
        active_ = nullptr;
    }

    const AudioMixerConfig& config = mixer_->Config();
    AudioOutputRequest request;
    request.sampleRate = config.sampleRate;
    request.layout = config.layout;
    request.deviceChannels = true;
    request.callbackFrames = config.blockFrames;
    request.device = swapTarget_;
    AudioOutputFormat negotiated;
    bool fellBack = false;
    if (auto attached = AttachBackend(*backend_, request, negotiated); attached) {
        active_ = backend_.Get();
        retryFailures_ = 0;
        swapInfo_.usingNull = false;
        swapInfo_.backendName = backend_->Name();
        (void)backend_->DeviceName(Span<char>(swapInfo_.deviceName));
        swapInfo_.backendError = ErrorCode::None;
        swapInfo_.backendNativeError = 0;
    } else {
        swapInfo_.backendError = attached.Error();
        swapInfo_.backendNativeError = backend_->LastNativeError();
        AudioOutputRequest nullRequest = request;
        nullRequest.device = AudioDeviceId{};
        if (auto nulled = AttachBackend(null_, nullRequest, negotiated); !nulled) {
            // Null조차 열지 못하면 출력이 없다(믹서·AudioRT는 남는다 — 다음 교체에서 다시 본다).
            Log::Error(LogAudio, "Audio output swap could not open the Null output ({Error})",
                       ErrorCodeName(nulled.Error()));
        } else {
            active_ = &null_;
        }

        swapInfo_.usingNull = true;
        swapInfo_.backendName = null_.Name();
        (void)null_.DeviceName(Span<char>(swapInfo_.deviceName));
        ++swapInfo_.swapFailures;
        fellBack = true;
        // Null에서 다시 열어 보는 재시도(Retry)가 실패한 것은 이미 Null이라 Info로 남긴다(같은
        // 원인의 Warning이 간격마다 쌓이지 않게 — 처음 실패는 Warning이다).
        if (swapReason_ == AudioDeviceSwapReason::Retry) {
            // 같은 원인이 간격마다 되풀이되므로 연달은 실패의 첫 번째만 Info, 나머지는 Debug다.
            if (retryFailures_++ == 0) {
                Log::Info(LogAudio,
                          "Audio output device is still unavailable ({Error}, native {Native}); "
                          "staying on Null output",
                          ErrorCodeName(attached.Error()), swapInfo_.backendNativeError);
            } else {
                Log::Debug(LogAudio, "Audio output device retry {Count} failed ({Error})",
                           retryFailures_, ErrorCodeName(attached.Error()));
            }
        } else {
            Log::Warning(LogAudio,
                         "Audio output swap ({Reason}) could not open a device ({Error}, native "
                         "{Native}); using Null output",
                         AudioDeviceSwapReasonName(swapReason_), ErrorCodeName(attached.Error()),
                         swapInfo_.backendNativeError);
        }
    }

    const uint64 elapsed = platform::MonotonicNanoseconds() - swapStartNanoseconds_;
    swapInfo_.format = negotiated;
    swapInfo_.format.layout = config.layout;
    swapInfo_.bufferCount = ring_.BufferCount();
    swapInfo_.lastSwapReason = swapReason_;
    swapInfo_.lastSwapNanoseconds = elapsed;
    ++swapInfo_.swaps;
    Log::Info(
        LogAudio,
        "Audio output swapped ({Reason}): {PreviousBackend}, device {PreviousDevice} -> {Backend}, "
        "device {Device} ({Choice}), {Channels} device channels, {Ms} ms",
        AudioDeviceSwapReasonName(swapReason_),
        previous.backendName != nullptr ? previous.backendName : "none",
        OutputDeviceLabel(previous), swapInfo_.backendName, OutputDeviceLabel(swapInfo_),
        OutputDeviceChoice(swapInfo_), negotiated.deviceChannels,
        elapsed / SwapNanosecondsPerMillisecond);
    swapState_.Store<MemoryOrder::Release>(fellBack ? SwapFellBack : SwapSucceeded);
}

Result<void> AudioOutputDevice::AttachBackend(AudioOutputBackend& backend,
                                              const AudioOutputRequest& request,
                                              AudioOutputFormat& negotiated) noexcept {
    auto format = backend.Open(request, callback_);
    if (!format) {
        backend.Close();
        return Result<void>::Failure(format.Error());
    }

    negotiated = format.Value();
    const AudioMixerConfig& config = mixer_->Config();
    // 믹서 rate는 바꾸지 않는다(다르면 backend·OS가 바꿔야 한다 — 3.50.8절).
    if (negotiated.sampleRate != config.sampleRate || negotiated.callbackFrames == 0) {
        backend.Close();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (negotiated.deviceChannels == 0) {
        negotiated.deviceChannels = ChannelCount(negotiated.layout);
        for (uint32 index = 0; index < MaxDeviceChannels; ++index) {
            negotiated.devicePositions[index] = ChannelAt(negotiated.layout, index);
        }
    } else {
        negotiated.layout = ChooseDeviceLayout(
            negotiated.deviceChannels, Span<const AudioChannel>(negotiated.devicePositions));
    }

    // 새 주기에 필요한 칸 수가 다르면 AudioRT를 멈춘 사이에 링을 다시 만든다(옛 콜백은 이미
    // 멈췄다).
    const uint32 bufferCount = ChooseOutputBufferCount(
        negotiated.callbackFrames, config.blockFrames, options_.requestedBufferCount);
    // 칸이 더 필요할 때만 다시 만든다(줄 때는 그대로 — 끊김 없이 지연만 남는다). 누계 계수는
    // 잇는다.
    if (bufferCount > ring_.BufferCount()) {
        const bool threaded = options_.renderMode == AudioRenderMode::Thread;
        if (threaded) {
            render_.Stop();
        }

        const AudioOutputRingCounters counters = ring_.CountersSnapshot();
        ring_.Shutdown();
        if (auto ring = ring_.Initialize(allocator_, bufferCount, config.blockFrames,
                                         ChannelCount(config.layout), &render_.WakeSignal());
            !ring) {
            backend.Close();
            return ring;
        }

        ring_.SeedCounters(counters);

        if (threaded) {
            if (auto started = render_.Start(); !started) {
                backend.Close();
                return started;
            }
        } else {
            RenderAvailable();
        }
    }

    if (auto table = ApplyDeviceTable(negotiated); !table) {
        backend.Close();
        return table;
    }

    if (auto started = backend.Start(); !started) {
        backend.Close();
        return Result<void>::Failure(started.Error());
    }

    swapInfo_.deviceLayout = negotiated.layout;
    return Result<void>::Success();
}

Result<void> AudioOutputDevice::ApplyDeviceTable(const AudioOutputFormat& negotiated) noexcept {
    const ChannelLayout mixerLayout = mixer_->Config().layout;
    const uint32 mixerChannels = ChannelCount(mixerLayout);
    const uint32 mapped = negotiated.deviceChannels < MaxDeviceChannels ? negotiated.deviceChannels
                                                                        : MaxDeviceChannels;
    uint8 slots[MaxDeviceChannels] = {};
    const Span<const AudioChannel> positions(negotiated.devicePositions);
    if (negotiated.layout == mixerLayout) {
        // 같은 레이아웃: 칸 대응(3.50.3절).
        const uint32 unmatched = MapDeviceChannels(mixerLayout, negotiated.deviceChannels,
                                                   positions, Span<uint8>(slots, mapped));
        (void)unmatched;
        return ring_.SetDeviceMap(negotiated.deviceChannels, Span<const uint8>(slots, mapped));
    }

    // 다른 레이아웃: 믹서 칸을 장치 레이아웃으로 AC-3 표로 바꾼 뒤 장치 칸에 놓는다(3.50.8절).
    ChannelMapMatrix map;
    if (auto made = Make2DChannelMap(mixerChannels, negotiated.layout, false, map); !made) {
        return made;
    }

    (void)MapDeviceChannels(negotiated.layout, negotiated.deviceChannels, positions,
                            Span<uint8>(slots, mapped));
    float gains[MaxDeviceChannels * MaxOutputChannels] = {};
    for (uint32 device = 0; device < mapped; ++device) {
        for (uint32 input = 0; input < mixerChannels; ++input) {
            gains[device * mixerChannels + input] =
                slots[device] == SilentDeviceChannel ? 0.0f : map.gains[input][slots[device]];
        }
    }

    return ring_.SetDeviceMatrix(
        negotiated.deviceChannels,
        Span<const float>(gains, static_cast<usize>(mapped) * mixerChannels));
}

} // namespace rocks::audio
