#include "MiniaudioCapturePermission.h"
#include "MiniaudioContext.h"
#include "MiniaudioSession.h"
#include "MiniaudioSupport.h"

#include <AudioMiniaudio/MiniaudioCapture.h>

#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <Platform/Thread.h>

#include <miniaudio.h>

namespace rocks::audio {

namespace {

constexpr char CaptureUnopenedName[] = "miniaudio";

// miniaudio capture 장치 backend다(3.57.45.7절). context·device는 Open에서 만들고 Close에서
// 거둔다. 콜백 장벽·장치 사건은 출력 backend(MiniaudioOutput — 3.34.2·3.50.8절)와 같다: 데이터
// 콜백은 진행 중 수(inFlight_)를 올린 뒤 수락 gate(accepting_)를 보고, 닫혀 있으면 callback을
// 부르지 않는다. Stop·Close·Start 실패는 gate를 닫고 진행 중 콜백이 끝날 때까지 기다린다. 둘 다
// seq_cst다.
//
// 장치 사건은 miniaudio 알림(Rocks가 멈추지 않은 정지)과 "Rocks가 시작했는데 장치가 돌지 않음"
// 상태 확인이다. 출력의 Windows endpoint 감시자는 붙이지 않는다(기본 재생 장치 변경 감시라 입력과
// 맞지 않는다 — 3.57.45.12절).
class MiniaudioCapture final : public AudioCaptureBackend {
public:
    using MemoryOrder = platform::MemoryOrder;
    using BackendChoice = miniaudio_support::MiniaudioBackendChoice;

    MiniaudioCapture(Allocator& allocator, const MiniaudioCaptureOptions& options) noexcept
        : allocator_(allocator),
          choice_(options.nullBackend ? BackendChoice::Null : BackendChoice::Device) {
        callbacks_.pUserData = &allocator_;
        callbacks_.onMalloc = &Malloc;
        callbacks_.onRealloc = &Realloc;
        callbacks_.onFree = &Free;
    }

    ~MiniaudioCapture() noexcept override {
        Close();
    }

    MiniaudioCapture(const MiniaudioCapture&) = delete;
    MiniaudioCapture& operator=(const MiniaudioCapture&) = delete;

    Result<AudioCaptureFormat> Open(const AudioCaptureRequest& request,
                                    AudioCaptureCallback& callback) noexcept override {
        using Made = Result<AudioCaptureFormat>;
        if (deviceOpen_) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        if (auto context = OpenContext(); !context) {
            return Made::Failure(context.Error());
        }

        if (choice_ == BackendChoice::Device) {
            if (auto acquired = miniaudio_support::AcquireAudioSession(SessionUse); !acquired) {
                CloseContext();
                native_ = 0;
                return Made::Failure(acquired.Error());
            }

            sessionHeld_ = true;
            sessionEpoch_ = miniaudio_support::AudioSessionEpoch();
        }

        // 장치 없음은 목록으로 판정한다(miniaudio가 Windows E_NOTFOUND를 MA_ERROR로 뭉갠다).
        // AAudio·OpenSL ES는 목록이 시험 stream을 열어 장치를 보므로(마이크 표시등이 깜빡이고
        // 일시적 점유가 장치 없음으로 보인다) 기본 장치 사전 확인을 건너뛰고 열기 결과를 쓴다.
        // iOS는 세션이 이미 확인했다.
        ma_device_id selected;
        const ma_device_id* deviceId = nullptr;
        const bool skipsList = context_.backend == ma_backend_aaudio ||
                               context_.backend == ma_backend_opensl ||
                               miniaudio_support::AudioSessionOwnsInput();
        if (!request.device.IsDefault()) {
            const ma_result found = miniaudio_support::FindMiniaudioDevice(
                context_, ma_device_type_capture, request.device, selected);
            if (found != MA_SUCCESS) {
                CloseContext();
                native_ = found;
                return Made::Failure(miniaudio_support::ErrorCodeFromMaCaptureResult(found));
            }

            deviceId = &selected;
        } else if (!skipsList) {
            auto present = CaptureDeviceCount();
            if (!present || present.Value() == 0) {
                CloseContext();
                if (present) {
                    native_ = miniaudio_support::MaNoDevice;
                }

                return Made::Failure(present ? ErrorCode::NotFound : present.Error());
            }
        }

        ma_device_config config = ma_device_config_init(ma_device_type_capture);
        config.capture.pDeviceID = deviceId;
        config.capture.format = ma_format_f32;
        config.capture.channels = request.channels;
        config.capture.pChannelMap = nullptr;
        config.sampleRate = request.sampleRate;
        config.periodSizeInFrames = request.callbackFrames;
        config.performanceProfile = ma_performance_profile_low_latency;
        // stream이 아무 크기나 조각으로 받으므로 miniaudio의 고정 크기 중간 버퍼를 끈다.
        config.noFixedSizedCallback = MA_TRUE;
        // 장치 교체는 제어 쪽 일이다(출력과 같다 — 자동 reroute는 알림 스레드에서 형식을 바꾼다).
        config.wasapi.noAutoStreamRouting = MA_TRUE;
        config.aaudio.noAutoStartAfterReroute = MA_TRUE;
        // 음성 처리(에코 제거 등)는 통화 preset, 아니면 가공이 가장 적은 음성 인식 preset이다.
        config.aaudio.inputPreset = request.voiceProcessing
                                        ? ma_aaudio_input_preset_voice_communication
                                        : ma_aaudio_input_preset_voice_recognition;
        config.dataCallback = &DataCallback;
        config.notificationCallback = &NotificationCallback;
        config.pUserData = this;
        callback_ = &callback;
        const ma_result initialized = ma_device_init(&context_, &config, &device_);
        if (initialized != MA_SUCCESS) {
            callback_ = nullptr;
            CloseContext();
            native_ = initialized;
            const ErrorCode error = miniaudio_support::ErrorCodeFromMaCaptureResult(initialized);
            NoteOpen(error);
            return Made::Failure(error);
        }

        deviceOpen_ = true;
        NoteOpen(ErrorCode::None);
        AudioCaptureFormat format;
        format.sampleRate = device_.sampleRate;
        format.channels = device_.capture.channels;
        format.callbackFrames = miniaudio_support::CallbackFramesUpperBound(
            device_.capture.internalPeriodSizeInFrames, device_.sampleRate,
            device_.capture.internalSampleRate);
        channels_ = format.channels;
        events_.Store<MemoryOrder::Relaxed>(0);
        intentionalStop_.Store<MemoryOrder::Relaxed>(0);
        return Made::Success(format);
    }

    Result<void> Start() noexcept override {
        if (!deviceOpen_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (SessionLost()) {
            // OS가 끊은 장치다. 새로 열어야 한다.
            native_ = 0;
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (sessionHeld_) {
            if (auto active = miniaudio_support::ActivateAudioSession(); !active) {
                native_ = 0;
                return active;
            }
        }

        accepting_.Store<MemoryOrder::SequentiallyConsistent>(1);
        intentionalStop_.Store<MemoryOrder::Release>(0);
        started_ = true;
        const ma_result started = ma_device_start(&device_);
        if (started != MA_SUCCESS) {
            // 시작 도중 실패해도 OS 스트림이 돌 수 있다. gate를 닫아 callback이 더 불리지 않게
            // 한다.
            CloseGate();
            started_ = false;
            native_ = started;
            return Result<void>::Failure(miniaudio_support::ErrorCodeFromMaCaptureResult(started));
        }

        return Result<void>::Success();
    }

    // 돌아오면 callback이 진행 중이지 않고 다시 불리지 않는다(gate 장벽).
    Result<void> Stop() noexcept override {
        if (!deviceOpen_) {
            return Result<void>::Success();
        }

        // 의도한 정지 표지를 ma_device_stop보다 먼저 세운다(그 정지 알림을 장치 잃음으로 보지
        // 않게).
        intentionalStop_.Store<MemoryOrder::Release>(1);
        started_ = false;
        ma_result stopped = MA_SUCCESS;
        if (!SessionLost() && ma_device_get_state(&device_) != ma_device_state_stopped) {
            stopped = ma_device_stop(&device_);
        }

        CloseGate();
        if (stopped != MA_SUCCESS) {
            native_ = stopped;
            return Result<void>::Failure(miniaudio_support::ErrorCodeFromMaCaptureResult(stopped));
        }

        return Result<void>::Success();
    }

    // ma_device_uninit은 0.11.26에서 먼저 멈추지 않으므로 Stop을 먼저 부른다(gate 장벽 포함).
    void Close() noexcept override {
        if (deviceOpen_) {
            (void)Stop();
            ma_device_uninit(&device_);
            deviceOpen_ = false;
        }

        callback_ = nullptr;
        CloseContext();
    }

    Result<uint32> EnumerateDevices(Span<AudioDeviceInfo> out) noexcept override {
        const bool temporary = !contextOpen_;
        if (temporary) {
            if (auto context = OpenContext(); !context) {
                return Result<uint32>::Failure(context.Error());
            }
        }

        ma_device_info* capture = nullptr;
        ma_uint32 count = 0;
        const ma_result listed =
            ma_context_get_devices(&context_, nullptr, nullptr, &capture, &count);
        if (listed != MA_SUCCESS) {
            native_ = listed;
            if (temporary) {
                CloseContext();
            }

            return Result<uint32>::Failure(miniaudio_support::ErrorCodeFromMaCaptureResult(listed));
        }

        // id가 칸에 들어가지 않는 장치는 고를 수 없으므로 내지 않고 전체 수에서도 뺀다.
        uint32 total = 0;
        char text[miniaudio_support::DeviceIdTextBytes];
        for (ma_uint32 index = 0; index < count; ++index) {
            if (miniaudio_support::EncodeMiniaudioDeviceId(context_.backend, capture[index].id,
                                                           Span<char>(text)) == 0) {
                continue;
            }

            if (total < out.Size()) {
                AudioDeviceInfo& info = out[total];
                platform::MemoryCopy(info.id.text, text, sizeof(text));
                (void)miniaudio_support::CopyDeviceName(
                    capture[index].name, sizeof(capture[index].name), Span<char>(info.name));
                info.isDefault = capture[index].isDefault != MA_FALSE;
            }

            ++total;
        }

        if (temporary) {
            CloseContext();
        }

        return Result<uint32>::Success(total);
    }

    const char* Name() const noexcept override {
        return contextOpen_ ? ma_get_backend_name(context_.backend) : CaptureUnopenedName;
    }

    int32 LastNativeError() const noexcept override {
        return native_;
    }

    // 장치 사건: miniaudio 정지 알림(Rocks가 멈추지 않은 것)과, Rocks가 시작했는데 장치가 돌지
    // 않는지의 상태 확인이다(자동 reroute를 끈 miniaudio는 장치를 뽑아도 알림을 내지 않을 수 있다).
    uint32 PollDeviceEvents() noexcept override {
        uint32 events = events_.Exchange<MemoryOrder::AcquireRelease>(0);
        if (deviceOpen_ && started_ && intentionalStop_.Load<MemoryOrder::Acquire>() == 0 &&
            ma_device_get_state(&device_) != ma_device_state_started) {
            events |= AudioDeviceEventLost;
        }

        if (deviceOpen_ && SessionLost()) {
            events |= AudioDeviceEventLost;
        }

        return events;
    }

private:
    static constexpr miniaudio_support::AudioSessionUse SessionUse =
        miniaudio_support::AudioSessionUse::Capture;

    // 연 뒤에 OS가 세션의 장치를 끊었는지다(iOS).
    bool SessionLost() const noexcept {
        return sessionHeld_ && miniaudio_support::AudioSessionEpoch() != sessionEpoch_;
    }

    static void* Malloc(size_t bytes, void* userData) noexcept {
        return miniaudio_support::AllocateForMiniaudio(bytes, userData);
    }

    static void* Realloc(void* address, size_t bytes, void* userData) noexcept {
        return miniaudio_support::ReallocateForMiniaudio(address, bytes, userData);
    }

    static void Free(void* address, void* userData) noexcept {
        miniaudio_support::FreeForMiniaudio(address, userData);
    }

    // miniaudio 알림(그 라이브러리 스레드): 정지는 Rocks가 멈추지 않은 것만, reroute는 늘 표지다.
    static void NotificationCallback(const ma_device_notification* notification) noexcept {
        auto& self = *static_cast<MiniaudioCapture*>(notification->pDevice->pUserData);
        if (notification->type == ma_device_notification_type_stopped &&
            self.intentionalStop_.Load<MemoryOrder::Acquire>() == 0) {
            (void)self.events_.FetchOr<MemoryOrder::Release>(AudioDeviceEventLost);
        } else if (notification->type == ma_device_notification_type_rerouted) {
            (void)self.events_.FetchOr<MemoryOrder::Release>(AudioDeviceEventRerouted);
        }
    }

    // 장치 콜백(miniaudio worker·OS 오디오 스레드)이다. gate가 열려 있을 때만 PCM을 넘긴다(할당·
    // 잠금·로그 없음).
    static void DataCallback(ma_device* device, void* output, const void* input,
                             ma_uint32 frameCount) noexcept {
        (void)output;
        auto& self = *static_cast<MiniaudioCapture*>(device->pUserData);
        self.inFlight_.FetchAdd<MemoryOrder::SequentiallyConsistent>(1);
        if (self.accepting_.Load<MemoryOrder::SequentiallyConsistent>() != 0 && input != nullptr) {
            AudioCaptureView view;
            view.data = static_cast<const float*>(input);
            view.frames = frameCount;
            view.channels = self.channels_;
            self.callback_->Captured(view);
        }

        self.inFlight_.FetchSub<MemoryOrder::Release>(1);
    }

    // gate를 닫고 진행 중 콜백이 끝날 때까지 기다린다(콜백 한 번 길이 이내 — 제어 쪽 대기).
    void CloseGate() noexcept {
        accepting_.Store<MemoryOrder::SequentiallyConsistent>(0);
        platform::SpinBackoff backoff;
        // 콜백의 inFlight 증가·gate 읽기와 짝을 이루는 Dekker 쌍이라 seq_cst로 읽는다.
        while (inFlight_.Load<MemoryOrder::SequentiallyConsistent>() != 0) {
            backoff.Pause();
        }
    }

    // 장치 열기 결과를 권한 상태에 반영한다(Windows 낙관 상태). null backend는 반영하지 않는다.
    void NoteOpen(ErrorCode result) const noexcept {
        if (choice_ == BackendChoice::Device) {
            miniaudio_support::NoteCaptureOpenResult(result);
        }
    }

    Result<uint32> CaptureDeviceCount() noexcept {
        ma_device_info* capture = nullptr;
        ma_uint32 count = 0;
        const ma_result listed =
            ma_context_get_devices(&context_, nullptr, nullptr, &capture, &count);
        if (listed != MA_SUCCESS) {
            native_ = listed;
            return Result<uint32>::Failure(miniaudio_support::ErrorCodeFromMaCaptureResult(listed));
        }

        return Result<uint32>::Success(count);
    }

    Result<void> OpenContext() noexcept {
        if (contextOpen_) {
            return Result<void>::Success();
        }

        ma_context_config config = ma_context_config_init();
        config.allocationCallbacks = callbacks_;
        // 세션 범주는 Open이 MiniaudioSession.h로 바꾼다.
        miniaudio_support::LeaveAudioSessionAlone(config);
        const ma_result initialized =
            miniaudio_support::InitMiniaudioContext(context_, config, choice_);
        if (initialized != MA_SUCCESS) {
            native_ = initialized;
            return Result<void>::Failure(
                miniaudio_support::ErrorCodeFromMaCaptureResult(initialized));
        }

        contextOpen_ = true;
        return Result<void>::Success();
    }

    void CloseContext() noexcept {
        if (contextOpen_) {
            (void)ma_context_uninit(&context_);
            contextOpen_ = false;
        }

        if (sessionHeld_) {
            sessionHeld_ = false;
            miniaudio_support::ReleaseAudioSession(SessionUse);
        }
    }

    Allocator& allocator_;
    BackendChoice choice_;
    ma_allocation_callbacks callbacks_{};
    ma_context context_{};
    ma_device device_{};
    AudioCaptureCallback* callback_ = nullptr;
    // 콜백 수락 gate와 진행 중 콜백 수다(클래스 주석의 장벽).
    platform::Atomic<uint32> accepting_;
    platform::Atomic<uint32> inFlight_;
    uint32 channels_ = 0;
    int32 native_ = 0;
    bool contextOpen_ = false;
    bool deviceOpen_ = false;
    // Open이 얻은 iOS 오디오 세션과 그때의 epoch다.
    bool sessionHeld_ = false;
    uint32 sessionEpoch_ = 0;
    // 장치 사건 표지, 의도한 정지, Rocks가 시작한 상태다.
    platform::Atomic<uint32> events_;
    platform::Atomic<uint32> intentionalStop_;
    bool started_ = false;
};

// registry에 넣는 장치 capture factory다(user 없음).
Result<UniquePtr<AudioCaptureBackend>> CreateDeviceCapture(void* user,
                                                           Allocator& allocator) noexcept {
    (void)user;
    return CreateMiniaudioCapture(allocator);
}

} // namespace

Result<UniquePtr<AudioCaptureBackend>>
CreateMiniaudioCapture(Allocator& allocator, const MiniaudioCaptureOptions& options) noexcept {
    auto made = UniquePtr<MiniaudioCapture>::TryMake(allocator, allocator, options);
    if (!made) {
        return Result<UniquePtr<AudioCaptureBackend>>::Failure(made.Error());
    }

    return Result<UniquePtr<AudioCaptureBackend>>::Success(
        UniquePtr<AudioCaptureBackend>(Move(made.Value())));
}

AudioCapturePermissionApi MiniaudioCapturePermission() noexcept {
    return miniaudio_support::PlatformCapturePermission();
}

bool RegisterMiniaudioCapture(AudioCaptureBackendRegistry& registry) noexcept {
    if (registry.Factory()) {
        return false;
    }

    AudioCaptureBackendFactory factory;
    factory.create = &CreateDeviceCapture;
    registry.SetFactory(factory);
    registry.SetPermission(MiniaudioCapturePermission());
    return true;
}

void UnregisterMiniaudioCapture(AudioCaptureBackendRegistry& registry) noexcept {
    if (registry.Factory().create == &CreateDeviceCapture) {
        registry.SetFactory(AudioCaptureBackendFactory{});
        registry.SetPermission(AudioCapturePermissionApi{});
    }
}

} // namespace rocks::audio
