#include <AudioMiniaudio/Private/MiniaudioCapturePermission.h>
#include <AudioMiniaudio/Private/MiniaudioSupport.h>

#include <Audio/AudioCaptureStream.h>
#include <AudioMiniaudio/MiniaudioCapture.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

#include <string.h>

using namespace rocks;
namespace miniaudio_capture_tests_file {

using namespace rocks::audio;
using namespace rocks::audio::miniaudio_support;

// AU10f8b miniaudio 마이크 입력 시험이다(Docs/Design/AudioSystem 3.57.45.8절). capture 오류 매핑과
// registry 등록은 결정적으로 본다. 장치 경로는 miniaudio null backend(wall-clock 타이머 스레드가
// 무음을 넘긴다)로 열기·시작·정지·닫기와 "콜백이 한 번 이상 왔다"만 본다. 콜백이 계수를 올리고
// 시험이 그 계수를 기다린다(상한은 멈춤 검출). PCM 내용은 보지 않는다(타이머 기반이다).

namespace {

// 다른 스레드(장치 worker)의 진행을 기다리는 상한이다. 넘으면 실패로 본다(멈춤 검출).
constexpr uint64 CaptureProgressTimeoutNs = 10ull * 1000 * 1000 * 1000;
constexpr uint32 NullRate = 48000;
constexpr uint32 NullCallbackFrames = 480;

Result<UniquePtr<AudioCaptureBackend>> ForeignCapture(void* user, Allocator& allocator) noexcept {
    (void)user;
    (void)allocator;
    return Result<UniquePtr<AudioCaptureBackend>>::Failure(ErrorCode::Unsupported);
}

// 콜백 수만 세는 시험 콜백이다(장치 worker 스레드가 부른다).
class CountingCapture final : public AudioCaptureCallback {
public:
    void Captured(const AudioCaptureView& view) noexcept override {
        if (view.data != nullptr && view.frames != 0) {
            frames_.FetchAdd<platform::MemoryOrder::Relaxed>(view.frames);
        }

        calls_.FetchAdd<platform::MemoryOrder::Release>(1);
        // Stop이 돌아온 뒤의 호출은 장벽 위반이다(시험 끝에 단언한다).
        if (stopReturned_.Load<platform::MemoryOrder::SequentiallyConsistent>() != 0) {
            lateCalls_.FetchAdd<platform::MemoryOrder::Relaxed>(1);
        }
    }

    uint64 Calls() const noexcept {
        return calls_.Load<platform::MemoryOrder::Acquire>();
    }

    uint64 Frames() const noexcept {
        return frames_.Load<platform::MemoryOrder::Relaxed>();
    }

    void MarkStopReturned(bool returned) noexcept {
        stopReturned_.Store<platform::MemoryOrder::SequentiallyConsistent>(returned ? 1 : 0);
    }

    uint64 LateCalls() const noexcept {
        return lateCalls_.Load<platform::MemoryOrder::Relaxed>();
    }

private:
    platform::Atomic<uint64> calls_;
    platform::Atomic<uint64> frames_;
    platform::Atomic<uint32> stopReturned_;
    platform::Atomic<uint64> lateCalls_;
};

template <typename Predicate>
bool WaitForCapture(Predicate&& predicate) noexcept {
    const uint64 deadline = platform::MonotonicNanoseconds() + CaptureProgressTimeoutNs;
    while (!predicate()) {
        if (platform::MonotonicNanoseconds() > deadline) {
            return false;
        }

        platform::YieldThread();
    }

    return true;
}

AudioCaptureRequest NullRequest() noexcept {
    AudioCaptureRequest request;
    request.sampleRate = NullRate;
    request.channels = 1;
    request.callbackFrames = NullCallbackFrames;
    return request;
}

UniquePtr<AudioCaptureBackend> MakeNullCapture(Allocator& allocator) noexcept {
    MiniaudioCaptureOptions options;
    options.nullBackend = true;
    auto made = CreateMiniaudioCapture(allocator, options);
    return made ? Move(made.Value()) : UniquePtr<AudioCaptureBackend>();
}

} // namespace

// capture 결과 매핑: 접근 거부는 권한 오류, 점유·메모리는 그대로, 장치 사라짐은 NotFound, 그 밖은
// Unsupported다. 출력 매핑은 접근 거부를 권한 오류로 보지 않는다.
TEST(Audio_Miniaudio_CaptureErrorMapping) {
    CHECK(ErrorCodeFromMaCaptureResult(MaSuccess) == ErrorCode::None);
    CHECK(ErrorCodeFromMaCaptureResult(MaAccessDenied) == ErrorCode::PermissionDenied);
    CHECK(ErrorCodeFromMaCaptureResult(MaBusy) == ErrorCode::Busy);
    CHECK(ErrorCodeFromMaCaptureResult(MaOutOfMemory) == ErrorCode::OutOfMemory);
    CHECK(ErrorCodeFromMaCaptureResult(MaDoesNotExist) == ErrorCode::NotFound);
    CHECK(ErrorCodeFromMaCaptureResult(MaNoDevice) == ErrorCode::NotFound);
    CHECK(ErrorCodeFromMaCaptureResult(-1) == ErrorCode::Unsupported);
    CHECK(ErrorCodeFromMaResult(MaAccessDenied) == ErrorCode::Unsupported);
}

// Android 권한 판정(순수 함수): 허용이면 늘 Granted, 요청 뒤 창이 pause·resume을 남기면 Denied, UI
// 스레드가 계수를 적기 전(Unarmed)·pause가 없음·아직 paused면 Pending, 표지 없으면 NotDetermined다.
TEST(Audio_Miniaudio_AndroidPermissionDecision) {
    using Mark = AndroidMicrophoneMark;
    CHECK(DecideAndroidMicrophone(true, Mark::Pending, 3, 9, true) ==
          AudioCapturePermission::Granted);
    CHECK(DecideAndroidMicrophone(true, Mark::Denied, 0, 0, false) ==
          AudioCapturePermission::Granted);
    CHECK(DecideAndroidMicrophone(false, Mark::None, 0, 5, true) ==
          AudioCapturePermission::NotDetermined);
    CHECK(DecideAndroidMicrophone(false, Mark::Denied, 0, 0, true) ==
          AudioCapturePermission::Denied);
    CHECK(DecideAndroidMicrophone(false, Mark::Pending, AndroidUnarmedPauses, 7, true) ==
          AudioCapturePermission::Pending);
    CHECK(DecideAndroidMicrophone(false, Mark::Pending, 4, 4, true) ==
          AudioCapturePermission::Pending);
    CHECK(DecideAndroidMicrophone(false, Mark::Pending, 4, 5, false) ==
          AudioCapturePermission::Pending);
    CHECK(DecideAndroidMicrophone(false, Mark::Pending, 4, 5, true) ==
          AudioCapturePermission::Denied);
}

// Windows 낙관 상태: 접근 거부면 Denied, 다시 열기 성공이면 Granted, 그 밖 실패(점유·Unsupported)는
// 상태를 바꾸지 않는다. 다른 플랫폼은 열기 결과를 반영하지 않는다.
TEST(Audio_Miniaudio_CaptureWindowsPermissionState) {
    if (!ROCKS_PLATFORM_WINDOWS) {
        return;
    }

    const AudioCapturePermissionApi permission = MiniaudioCapturePermission();
    NoteCaptureOpenResult(ErrorCode::None);
    CHECK(permission.Query() == AudioCapturePermission::Granted);
    NoteCaptureOpenResult(ErrorCode::Busy);
    CHECK(permission.Query() == AudioCapturePermission::Granted);
    NoteCaptureOpenResult(ErrorCode::PermissionDenied);
    CHECK(permission.Query() == AudioCapturePermission::Denied);
    NoteCaptureOpenResult(ErrorCode::Unsupported);
    CHECK(permission.Query() == AudioCapturePermission::Denied);
    CHECK(permission.Request());
    CHECK(permission.Query() == AudioCapturePermission::Denied);
    NoteCaptureOpenResult(ErrorCode::None);
    CHECK(permission.Query() == AudioCapturePermission::Granted);
}

// 등록: 빈 registry에 factory·권한 API를 넣고, 이미 있으면 존중한다. 빼기는 자기 것만 지운다.
// 런타임 권한 창은 Windows에만 없다.
TEST(Audio_Miniaudio_CaptureRegistry) {
    AudioCaptureBackendRegistry registry;
    CHECK(RegisterMiniaudioCapture(registry));
    CHECK(static_cast<bool>(registry.Factory()));
    const AudioCapturePermissionApi permission = registry.Permission();
    CHECK(permission.IsValid());
    CHECK(permission.runtimePrompt == !ROCKS_PLATFORM_WINDOWS);
    CHECK(!RegisterMiniaudioCapture(registry));
    UnregisterMiniaudioCapture(registry);
    CHECK(!registry.Factory());
    CHECK(!registry.Permission().IsValid());

    AudioCaptureBackendFactory foreign;
    foreign.create = &ForeignCapture;
    registry.SetFactory(foreign);
    CHECK(!RegisterMiniaudioCapture(registry));
    UnregisterMiniaudioCapture(registry);
    CHECK(registry.Factory().create == &ForeignCapture);
    CHECK(!registry.Permission().IsValid());
}

// null backend 수명: 열기 전 이름, 열거, 열기 협상, 시작 뒤 콜백, Stop 뒤 늦은 콜백 없음, 다시
// 시작, 여러 번 닫기, 없는 id는 NotFound다. null 열기는 권한 상태를 바꾸지 않는다.
TEST(Audio_Miniaudio_CaptureNullBackend) {
    SystemAllocator allocator;
    const AudioCapturePermission before = MiniaudioCapturePermission().Query();
    UniquePtr<AudioCaptureBackend> backend = MakeNullCapture(allocator);
    REQUIRE(backend);
    CHECK(strcmp(backend->Name(), "miniaudio") == 0);
    CHECK(backend->Stop());
    backend->Close();

    AudioDeviceInfo devices[4];
    auto listed = backend->EnumerateDevices(Span<AudioDeviceInfo>(devices));
    REQUIRE(listed);
    CHECK(listed.Value() >= 1);
    CHECK(devices[0].id.text[0] != '\0');

    CountingCapture callback;
    auto format = backend->Open(NullRequest(), callback);
    REQUIRE(format);
    CHECK(format.Value().channels == 1);
    CHECK(format.Value().sampleRate == NullRate);
    CHECK(format.Value().callbackFrames > 0);
    CHECK(strcmp(backend->Name(), "miniaudio") != 0);
    CHECK(backend->Open(NullRequest(), callback).Error() == ErrorCode::InvalidArgument);

    CHECK(backend->Start());
    CHECK(WaitForCapture([&callback]() noexcept { return callback.Calls() >= 1; }));
    CHECK(callback.Frames() > 0);
    CHECK(backend->Stop());
    callback.MarkStopReturned(true);
    CHECK(backend->PollDeviceEvents() == 0);

    callback.MarkStopReturned(false);
    const uint64 beforeRestart = callback.Calls();
    CHECK(backend->Start());
    CHECK(WaitForCapture(
        [&callback, beforeRestart]() noexcept { return callback.Calls() > beforeRestart; }));
    CHECK(backend->Stop());
    callback.MarkStopReturned(true);
    backend->Close();
    backend->Close();
    CHECK(callback.LateCalls() == 0);
    callback.MarkStopReturned(false);

    // 열거로 얻은 id로 다시 열고, 없는 id는 NotFound다.
    AudioCaptureRequest chosen = NullRequest();
    chosen.device = devices[0].id;
    CHECK(static_cast<bool>(backend->Open(chosen, callback)));
    backend->Close();
    constexpr char Missing[] = "rocks-no-such-device";
    memcpy(chosen.device.text, Missing, sizeof(Missing));
    CHECK(backend->Open(chosen, callback).Error() == ErrorCode::NotFound);
    CHECK(MiniaudioCapturePermission().Query() == before);
}

// stream 끝까지: null backend로 연 AudioCaptureStream이 Running이 되고 PCM이 링에 쌓이며, Shutdown
// 뒤 Closed다.
TEST(Audio_Miniaudio_CaptureNullStream) {
    SystemAllocator allocator;
    UniquePtr<AudioCaptureBackend> backend = MakeNullCapture(allocator);
    REQUIRE(backend);
    auto opened = AudioCaptureStream::TryOpen(NullRequest(), Move(backend),
                                              AudioCapturePermissionApi{}, {}, allocator);
    REQUIRE(opened);
    AudioCaptureStream& stream = *opened.Value();
    CHECK(stream.State() == AudioCaptureState::Running);
    CHECK(strcmp(stream.BackendName(), "Null") == 0);
    CHECK(WaitForCapture([&stream]() noexcept { return stream.Stats().capturedFrames > 0; }));
    CHECK(stream.Update() == 0);
    CHECK(stream.State() == AudioCaptureState::Running);
    stream.Shutdown();
    CHECK(stream.State() == AudioCaptureState::Closed);
}

// 장치 backend 열거는 장치가 없어도(CI) 실패를 돌려줄 뿐 멈추지 않는다. iOS는 모바일 세션 전까지
// UnsupportedCapability다.
TEST(Audio_Miniaudio_CaptureDeviceEnumerate) {
    SystemAllocator allocator;
    auto made = CreateMiniaudioCapture(allocator);
    REQUIRE(made);
    AudioDeviceInfo devices[8];
    auto listed = made.Value()->EnumerateDevices(Span<AudioDeviceInfo>(devices));
    if (ROCKS_PLATFORM_IOS) {
        CHECK(listed.Error() == ErrorCode::UnsupportedCapability);
        return;
    }

    if (listed) {
        const uint32 shown = listed.Value() < 8 ? listed.Value() : 8;
        for (uint32 index = 0; index < shown; ++index) {
            CHECK(devices[index].id.text[0] != '\0');
        }
    } else {
        CHECK(listed.Error() == ErrorCode::Unsupported || listed.Error() == ErrorCode::NotFound);
    }
}

} // namespace miniaudio_capture_tests_file
