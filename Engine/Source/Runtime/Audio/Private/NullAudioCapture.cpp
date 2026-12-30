#include <Audio/NullAudioCapture.h>

#include <Core/Move.h>
#include <Core/Memory/UniquePtr.h>

// 장치 없는 capture 시험 backend다(Docs/Design/AudioSystem 3.57.45.5절).
namespace rocks::audio {

using platform::MemoryOrder;

namespace {

constexpr char NullCaptureDeviceName[] = "Null Capture";

} // namespace

NullAudioCapture::~NullAudioCapture() noexcept {
    Close();
}

Result<AudioCaptureFormat> NullAudioCapture::Open(const AudioCaptureRequest& request,
                                                  AudioCaptureCallback& callback) noexcept {
    if (failOpen_ != ErrorCode::None) {
        return Result<AudioCaptureFormat>::Failure(failOpen_);
    }

    format_.sampleRate =
        request.sampleRate != 0 ? request.sampleRate : NullCaptureDefaultSampleRate;
    format_.channels = request.channels;
    format_.callbackFrames =
        request.callbackFrames != 0 ? request.callbackFrames : NullCaptureDefaultCallbackFrames;
    callback_ = &callback;
    return Result<AudioCaptureFormat>::Success(format_);
}

Result<void> NullAudioCapture::Start() noexcept {
    if (callback_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    return Result<void>::Success();
}

Result<void> NullAudioCapture::Stop() noexcept {
    started_ = false;
    return Result<void>::Success();
}

void NullAudioCapture::Close() noexcept {
    started_ = false;
    callback_ = nullptr;
}

Result<uint32> NullAudioCapture::EnumerateDevices(Span<AudioDeviceInfo> out) noexcept {
    if (!out.IsEmpty()) {
        out[0] = AudioDeviceInfo{};
        for (usize index = 0; index + 1 < sizeof(NullCaptureDeviceName); ++index) {
            out[0].name[index] = NullCaptureDeviceName[index];
        }

        out[0].isDefault = true;
    }

    return Result<uint32>::Success(1);
}

const char* NullAudioCapture::Name() const noexcept {
    return "Null";
}

int32 NullAudioCapture::LastNativeError() const noexcept {
    return 0;
}

uint32 NullAudioCapture::PollDeviceEvents() noexcept {
    return events_.Exchange<MemoryOrder::AcquireRelease>(0);
}

void NullAudioCapture::SignalLost() noexcept {
    (void)events_.FetchOr<MemoryOrder::Release>(AudioDeviceEventLost);
}

bool NullAudioCapture::Push(const float* interleaved, uint32 frames) noexcept {
    if (!started_ || callback_ == nullptr) {
        return false;
    }

    AudioCaptureView view;
    view.data = interleaved;
    view.frames = frames;
    view.channels = format_.channels;
    callback_->Captured(view);
    return true;
}

void NullAudioCapturePermission::SetState(AudioCapturePermission state) noexcept {
    state_.Store<MemoryOrder::Release>(static_cast<uint32>(state));
}

AudioCapturePermission NullAudioCapturePermission::State() const noexcept {
    return static_cast<AudioCapturePermission>(state_.Load<MemoryOrder::Acquire>());
}

void NullAudioCapturePermission::Resolve(bool granted) noexcept {
    uint32 expected = static_cast<uint32>(AudioCapturePermission::Pending);
    const AudioCapturePermission result =
        granted ? AudioCapturePermission::Granted : AudioCapturePermission::Denied;
    (void)state_.CompareExchangeStrong<MemoryOrder::AcquireRelease, MemoryOrder::Acquire>(
        expected, static_cast<uint32>(result));
}

AudioCapturePermissionApi NullAudioCapturePermission::Api() noexcept {
    AudioCapturePermissionApi api;
    api.user = this;
    api.query = &QueryThunk;
    api.request = &RequestThunk;
    api.runtimePrompt = runtimePrompt_;
    return api;
}

AudioCapturePermission NullAudioCapturePermission::QueryThunk(void* user) noexcept {
    return static_cast<NullAudioCapturePermission*>(user)->State();
}

Result<void> NullAudioCapturePermission::RequestThunk(void* user) noexcept {
    auto& self = *static_cast<NullAudioCapturePermission*>(user);
    (void)self.requests_.FetchAdd<MemoryOrder::Relaxed>(1);
    if (self.requestError_ != ErrorCode::None) {
        return Result<void>::Failure(self.requestError_);
    }

    if (self.runtimePrompt_ && self.State() != AudioCapturePermission::Pending &&
        self.State() != AudioCapturePermission::Granted) {
        self.SetState(AudioCapturePermission::Pending);
    }

    return Result<void>::Success();
}

void NullAudioCaptureHost::Register(AudioCaptureBackendRegistry& registry) noexcept {
    AudioCaptureBackendFactory factory;
    factory.user = this;
    factory.create = &CreateThunk;
    registry.SetFactory(factory);
    registry.SetPermission(permission_.Api());
}

Result<UniquePtr<AudioCaptureBackend>>
NullAudioCaptureHost::CreateThunk(void* user, Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<AudioCaptureBackend>>;
    auto& self = *static_cast<NullAudioCaptureHost*>(user);
    auto made = UniquePtr<NullAudioCapture>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    made.Value()->FailOpen(self.failNextOpen_);
    self.failNextOpen_ = ErrorCode::None;
    self.last_ = made.Value().Get();
    ++self.created_;
    return Made::Success(UniquePtr<AudioCaptureBackend>(Move(made.Value())));
}

} // namespace rocks::audio
