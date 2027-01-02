#include "OutputDeviceText.h"

#include <Audio/AudioLog.h>
#include <Audio/AudioOutputDevice.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/FloatingPointEnvironment.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::audio::AudioOutputBackendRegistry)

namespace rocks::audio {

namespace {

const char* PriorityName(platform::ThreadPriority priority) noexcept {
    switch (priority) {
    case platform::ThreadPriority::Lowest:
        return "Lowest";
    case platform::ThreadPriority::BelowNormal:
        return "BelowNormal";
    case platform::ThreadPriority::Normal:
        return "Normal";
    case platform::ThreadPriority::AboveNormal:
        return "AboveNormal";
    case platform::ThreadPriority::Highest:
        return "Highest";
    }

    return "Unknown";
}

// 믹서가 받는 출력 레이아웃이다(Mono·Stereo·Quad·5.1·7.1 — 3.50.2절).
bool IsSupportedOutputLayout(ChannelLayout layout) noexcept {
    return static_cast<uint32>(layout) <= static_cast<uint32>(ChannelLayout::Surround71);
}

const char* ChannelName(AudioChannel channel) noexcept {
    switch (channel) {
    case AudioChannel::FrontLeft:
        return "FL";
    case AudioChannel::FrontRight:
        return "FR";
    case AudioChannel::FrontCenter:
        return "FC";
    case AudioChannel::LowFrequency:
        return "LFE";
    case AudioChannel::SideLeft:
        return "SL";
    case AudioChannel::SideRight:
        return "SR";
    case AudioChannel::BackLeft:
        return "BL";
    case AudioChannel::BackRight:
        return "BR";
    case AudioChannel::None:
        break;
    }

    return "None";
}

} // namespace

AudioOutputDevice::AudioOutputDevice(Allocator& allocator,
                                     const AudioOutputDeviceOptions& options) noexcept
    : allocator_(allocator), options_(options), null_(allocator, options.nullMode),
      callback_(ring_) {
    null_.SetDeviceChannels(options.nullDeviceChannels,
                            Span<const AudioChannel>(options.nullDevicePositions));
}

AudioOutputDevice::~AudioOutputDevice() noexcept {
    Close();
}

Result<UniquePtr<AudioOutputDevice>>
AudioOutputDevice::TryOpen(const AudioMixerConfig& mixerConfig,
                           UniquePtr<AudioOutputBackend> backend, const AudioOutputRequest& request,
                           const AudioOutputDeviceOptions& options, Allocator& allocator) noexcept {
    auto made = UniquePtr<AudioOutputDevice>::TryMake(allocator, allocator, options);
    if (!made) {
        return Result<UniquePtr<AudioOutputDevice>>::Failure(made.Error());
    }

    // AU2 믹서는 Mono·Stereo만 낸다(다채널은 AU9). 설정 오류라 Null로도 같으므로 바로 거부한다.
    if (!IsSupportedOutputLayout(mixerConfig.layout)) {
        return Result<UniquePtr<AudioOutputDevice>>::Failure(ErrorCode::InvalidArgument);
    }

    AudioOutputDevice& device = *made.Value();
    // backend에는 믹서 설정의 layout을 요청한다(request.layout은 쓰지 않는다 — 3.33.4절).
    AudioOutputRequest effective = request;
    effective.layout = mixerConfig.layout;
    if (effective.callbackFrames == 0) {
        effective.callbackFrames = mixerConfig.blockFrames;
    }

    device.info_.device = request.device;
    device.backend_ = Move(backend);
    if (device.backend_) {
        // 스레드 렌더는 backend Open·Close를 장치 작업 스레드에서 한다(3.50.8절 — COM 스레드
        // 일관성). 스레드를 만들지 못하면 이 스레드에서 연다(교체는 그 뒤 Unsupported).
        if (options.renderMode == AudioRenderMode::Thread) {
            if (auto thread = device.StartSwapThread(); !thread) {
                Log::Warning(LogAudio, "Audio device thread could not start ({Error})",
                             ErrorCodeName(thread.Error()));
            }
        }

        struct OpenCall {
            AudioOutputDevice* device;
            const AudioMixerConfig* config;
            const AudioOutputRequest* request;
            Result<void> result = Result<void>::Success();
        };
        OpenCall call{&device, &mixerConfig, &effective};
        device.RunOnDeviceThread(
            [](void* context) noexcept {
                auto& open = *static_cast<OpenCall*>(context);
                open.result =
                    open.device->OpenWith(*open.device->backend_, *open.config, *open.request);
            },
            &call);
        if (Result<void>& opened = call.result; !opened) {
            // 실 backend 실패는 Null로 진행하고 원래 오류를 남긴다(3.33.4절). 설정 오류와 메모리
            // 부족은 Null로도 같으므로 그대로 돌려준다.
            if (opened.Error() == ErrorCode::InvalidArgument ||
                opened.Error() == ErrorCode::OutOfMemory) {
                return Result<UniquePtr<AudioOutputDevice>>::Failure(opened.Error());
            }

            device.info_.backendError = opened.Error();
            device.info_.backendNativeError = device.backend_->LastNativeError();
            Log::Warning(LogAudio,
                         "Audio output backend {Backend} failed ({Error}, native {Native}); using "
                         "Null output",
                         device.backend_->Name(), ErrorCodeName(opened.Error()),
                         device.info_.backendNativeError);
        }
    }

    if (device.active_ == nullptr) {
        // Null은 장치가 없으므로 rate 0(장치 기본)을 믹서 설정의 rate로 바꾼다.
        AudioOutputRequest nullRequest = effective;
        if (nullRequest.sampleRate == 0) {
            nullRequest.sampleRate = mixerConfig.sampleRate;
        }

        if (auto opened = device.OpenWith(device.null_, mixerConfig, nullRequest); !opened) {
            return Result<UniquePtr<AudioOutputDevice>>::Failure(opened.Error());
        }

        device.info_.usingNull = true;
    }

    const AudioOutputDeviceInfo& info = device.info_;
    Log::Info(LogAudio,
              "Audio output opened: {Backend}, device {Device} ({Choice}), {Rate} Hz, {Channels} "
              "channels, callback {Callback} frames, {Buffers} buffers of {Block} frames, AudioRT "
              "priority {Priority}",
              info.backendName, OutputDeviceLabel(info), OutputDeviceChoice(info),
              info.format.sampleRate, ChannelCount(info.format.layout), info.format.callbackFrames,
              info.bufferCount, device.mixer_->Config().blockFrames,
              info.priorityKnown ? PriorityName(info.priority) : "unknown");
    return Result<UniquePtr<AudioOutputDevice>>::Success(Move(made.Value()));
}

// backend 하나로 연다. 실패하면 이 시도가 만든 것을 모두 되돌린다(active_는 비운 채).
Result<void> AudioOutputDevice::OpenWith(AudioOutputBackend& backend,
                                         const AudioMixerConfig& mixerConfig,
                                         const AudioOutputRequest& request) noexcept {
    auto format = backend.Open(request, callback_);
    if (!format) {
        backend.Close();
        return Result<void>::Failure(
            format.Error() == ErrorCode::InvalidArgument ? ErrorCode::Unsupported : format.Error());
    }

    AudioOutputFormat negotiated = format.Value();
    if (!IsSupportedOutputLayout(negotiated.layout) ||
        !IsValidMixSampleRate(negotiated.sampleRate) || negotiated.callbackFrames == 0) {
        backend.Close();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 장치 칸 수·위치(3.50.3절): 장치 기본 채널로 열었으면 위치로 레이아웃을 고른다. 칸 수가 없으면
    // 레이아웃 칸 그대로다.
    if (negotiated.deviceChannels == 0) {
        negotiated.deviceChannels = ChannelCount(negotiated.layout);
        for (uint32 index = 0; index < MaxDeviceChannels; ++index) {
            negotiated.devicePositions[index] = ChannelAt(negotiated.layout, index);
        }
    } else if (request.deviceChannels) {
        negotiated.layout = ChooseDeviceLayout(
            negotiated.deviceChannels, Span<const AudioChannel>(negotiated.devicePositions));
    }

    uint8 deviceMap[MaxDeviceChannels] = {};
    const uint32 mapped = negotiated.deviceChannels < MaxDeviceChannels ? negotiated.deviceChannels
                                                                        : MaxDeviceChannels;
    const uint32 unmatched = MapDeviceChannels(negotiated.layout, negotiated.deviceChannels,
                                               Span<const AudioChannel>(negotiated.devicePositions),
                                               Span<uint8>(deviceMap, mapped));
    if (negotiated.deviceChannels > MaxDeviceChannels) {
        Log::Info(LogAudio,
                  "Audio output device has {Channels} channels; channels after {Limit} are silent",
                  negotiated.deviceChannels, MaxDeviceChannels);
    }

    for (uint32 index = 0; index < ChannelCount(negotiated.layout); ++index) {
        if ((unmatched >> index) & 1u) {
            Log::Warning(LogAudio,
                         "Audio output channel {Channel} has no device speaker and is not played",
                         ChannelName(ChannelAt(negotiated.layout, index)));
        }
    }

    // 장치가 rate와 layout(출력 채널 수)을 정한다(UE FMixerDevice와 같다). 믹서 설정의 나머지는
    // 그대로다.
    AudioMixerConfig config = mixerConfig;
    // 꼬리의 가장 긴 길이는 시간이라 정해진 rate로 옮긴다.
    // 0인 값은 그대로 두어 믹서가 검사한다.
    if (mixerConfig.sampleRate != 0 && mixerConfig.maxTailFrames != 0) {
        const uint64 tailFrames = static_cast<uint64>(mixerConfig.maxTailFrames) *
                                  negotiated.sampleRate / mixerConfig.sampleRate;
        config.maxTailFrames = static_cast<uint32>(
            math::Clamp(tailFrames, uint64{1}, uint64{NumericLimits<uint32>::Max()}));
    }

    config.sampleRate = negotiated.sampleRate;
    config.layout = negotiated.layout;
    auto mixer = AudioMixer::TryCreate(config, allocator_);
    if (!mixer) {
        backend.Close();
        return Result<void>::Failure(mixer.Error());
    }

    mixer_ = Optional<AudioMixer>(Move(mixer.Value()));
    const uint32 bufferCount = ChooseOutputBufferCount(
        format.Value().callbackFrames, config.blockFrames, options_.requestedBufferCount);
    const uint32 channels = ChannelCount(config.layout);
    if (auto ring = ring_.Initialize(allocator_, bufferCount, config.blockFrames, channels,
                                     &render_.WakeSignal());
        !ring) {
        mixer_ = NullOpt;
        backend.Close();
        return ring;
    }

    if (auto map =
            ring_.SetDeviceMap(negotiated.deviceChannels, Span<const uint8>(deviceMap, mapped));
        !map) {
        ring_.Shutdown();
        mixer_ = NullOpt;
        backend.Close();
        return map;
    }

    if (auto render = render_.Initialize(allocator_, *mixer_, ring_, options_.commandCapacity);
        !render) {
        ring_.Shutdown();
        mixer_ = NullOpt;
        backend.Close();
        return render;
    }

    // 링을 채운 뒤 backend를 시작한다(첫 콜백이 underrun이 아니게).
    if (options_.renderMode == AudioRenderMode::Thread) {
        if (auto started = render_.Start(); !started) {
            render_.Shutdown();
            ring_.Shutdown();
            mixer_ = NullOpt;
            backend.Close();
            return started;
        }
    } else {
        RenderAvailable();
    }

    if (auto started = backend.Start(); !started) {
        // Start가 콜백을 이미 시작한 뒤 실패했을 수 있다. backend를 먼저 닫아(Close는 콜백 종료
        // 장벽을 포함한다) 링을 읽는 콜백이 없게 한 뒤에 AudioRT·링·믹서를 거둔다.
        backend.Close();
        render_.Stop();
        render_.Shutdown();
        ring_.Shutdown();
        mixer_ = NullOpt;
        return Result<void>::Failure(started.Error() == ErrorCode::InvalidArgument
                                         ? ErrorCode::Unsupported
                                         : started.Error());
    }

    active_ = &backend;
    started_ = true;
    info_.format = negotiated;
    info_.bufferCount = bufferCount;
    info_.backendName = backend.Name();
    (void)backend.DeviceName(Span<char>(info_.deviceName));
    info_.priorityKnown = render_.AppliedPriority(info_.priority);
    return Result<void>::Success();
}

void AudioOutputDevice::RenderAvailable() noexcept {
    // 수동 방식: 이 스레드가 AudioRT다. 실시간 FP 환경 안에서 렌더한다.
    platform::RunWithRealtimeAudioFloatingPoint(
        [](void* context) noexcept { static_cast<AudioRenderThread*>(context)->RenderAvailable(); },
        &render_);
}

void AudioOutputDevice::CloseActive() noexcept {
    if (active_ == nullptr) {
        return;
    }

    // Stop이 돌아오면 콜백이 더 불리지 않는다(3.7.1절). 그 뒤에만 AudioRT·링을 거둔다.
    (void)active_->Stop();
    render_.Stop();
    active_->Close();
    render_.Shutdown();
    ring_.Shutdown();
    // 믹서는 남긴다. 제어 쪽이 닫은 뒤에 버스·생성기를 놓는다(3.60.4a절 종료).
    active_ = nullptr;
    started_ = false;
}

void AudioOutputDevice::Close() noexcept {
    if (active_ != nullptr) {
        Log::Info(LogAudio, "Audio output closed: {Backend}", info_.backendName);
    }

    // 진행 중인 교체가 끝난 뒤 장치 작업 스레드에서 닫는다(3.50.8절 — 연 스레드에서 닫는다).
    RunOnDeviceThread(
        [](void* context) noexcept { static_cast<AudioOutputDevice*>(context)->CloseActive(); },
        this);
    StopSwapThread();
    backend_.Reset();
}

} // namespace rocks::audio
