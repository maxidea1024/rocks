#include "MicrophoneLoopback.h"

#include <Audio/AudioCaptureStream.h>
#include <Audio/AudioOutputDevice.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Thread.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::audio;

inline constexpr LogCategory LogSandboxMicrophone{"Sandbox.Microphone"};

constexpr uint32 MicrophoneMillisecondsPerSecond = 1000;
// 권한 창의 답을 기다리는 상한과 확인 간격이다(사람이 누르는 창이라 넉넉히 둔다).
constexpr uint32 PermissionWaitMilliseconds = 60 * 1000;
constexpr uint32 PermissionPollMilliseconds = 100;
// 출력 콜백 크기 요청이다(믹서 블록과 같게).
constexpr uint32 LoopbackCallbackFrames = DefaultMixBlockFrames;

int MicrophoneFail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogSandboxMicrophone, "Microphone loopback: {What} failed: {Error}", what,
               ErrorCodeName(error));
    return 1;
}

// 런타임 권한 창이 있으면 권한을 요청하고 답을 기다린다. 허용이면 참이다. 창이 없는
// 플랫폼(Windows)은 열기 결과가 판정하므로 참이다.
bool AwaitPermission(const AudioCapturePermissionApi& permission) noexcept {
    if (!permission.IsValid() || !permission.runtimePrompt) {
        return true;
    }

    AudioCapturePermission state = permission.Query();
    if (state == AudioCapturePermission::NotDetermined || state == AudioCapturePermission::Denied) {
        if (auto requested = permission.Request(); !requested) {
            Log::Error(LogSandboxMicrophone, "Microphone permission request failed: {Error}",
                       ErrorCodeName(requested.Error()));
            return false;
        }

        Log::Info(LogSandboxMicrophone, "Waiting for the microphone permission dialog");
    }

    for (uint32 waited = 0; waited < PermissionWaitMilliseconds;
         waited += PermissionPollMilliseconds) {
        state = permission.Query();
        if (state != AudioCapturePermission::Pending) {
            break;
        }

        platform::SleepFor(PermissionPollMilliseconds);
    }

    if (state != AudioCapturePermission::Granted) {
        Log::Error(LogSandboxMicrophone, "Microphone permission is {State}",
                   AudioCapturePermissionName(state));
        return false;
    }

    return true;
}

int PlayMicrophone(Allocator& allocator, AudioOutputBackendRegistry& output,
                   AudioCaptureBackendRegistry& capture, uint32 seconds) noexcept {
    if (!capture.Factory()) {
        Log::Warning(LogSandboxMicrophone,
                     "Microphone loopback: no audio capture backend is registered; not judged");
        return 2;
    }

    const AudioCapturePermissionApi permission = capture.Permission();
    if (!AwaitPermission(permission)) {
        return 1;
    }

    UniquePtr<AudioOutputBackend> outputBackend;
    if (AudioOutputBackendFactory factory = output.Factory()) {
        auto made = factory(allocator);
        if (!made) {
            return MicrophoneFail("output backend creation", made.Error());
        }

        outputBackend = Move(made.Value());
    }

    AudioOutputRequest outputRequest;
    outputRequest.callbackFrames = LoopbackCallbackFrames;
    auto opened = AudioOutputDevice::TryOpen(AudioMixerConfig{}, Move(outputBackend), outputRequest,
                                             AudioOutputDeviceOptions{}, allocator);
    if (!opened) {
        return MicrophoneFail("output device open", opened.Error());
    }

    AudioOutputDevice& device = *opened.Value();
    auto captureBackend = capture.Factory().Create(allocator);
    if (!captureBackend) {
        device.Close();
        return MicrophoneFail("capture backend creation", captureBackend.Error());
    }

    // 장치 기본 rate·주기, mono다.
    AudioCaptureRequest request;
    auto stream = AudioCaptureStream::TryOpen(request, Move(captureBackend.Value()), permission,
                                              AudioCaptureOptions{}, allocator);
    if (!stream) {
        device.Close();
        if (stream.Error() == ErrorCode::NotFound) {
            Log::Warning(LogSandboxMicrophone, "Microphone loopback: no microphone; not judged");
            return 2;
        }

        return MicrophoneFail("capture open", stream.Error());
    }

    AudioCaptureStream& microphone = *stream.Value();
    AudioMixer& mixer = device.Mixer();
    auto generator = microphone.CreateGenerator(allocator);
    if (!generator) {
        microphone.Shutdown();
        device.Close();
        return MicrophoneFail("capture generator", generator.Error());
    }

    auto clip = mixer.RegisterGenerator(Move(generator.Value()), allocator);
    if (!clip) {
        microphone.Shutdown();
        device.Close();
        return MicrophoneFail("generator registration", clip.Error());
    }

    auto voice = mixer.AcquireVoice();
    if (!voice) {
        microphone.Shutdown();
        device.Close();
        return MicrophoneFail("voice", voice.Error());
    }

    auto play = mixer.PreparePlay(voice.Value(), clip.Value(), 0, false, AudioVoiceParams{});
    if (!play) {
        microphone.Shutdown();
        device.Close();
        return MicrophoneFail("loopback play", play.Error());
    }

    if (auto submitted = device.Submit(play.Value()); !submitted) {
        microphone.Shutdown();
        device.Close();
        return MicrophoneFail("loopback submit", submitted.Error());
    }

    Log::Info(LogSandboxMicrophone,
              "Microphone loopback: speak into the microphone for {Seconds} s (use headphones — "
              "speakers howl)",
              seconds);
    for (uint32 second = 0; second < seconds; ++second) {
        platform::SleepFor(MicrophoneMillisecondsPerSecond);
        if (microphone.Update() != 0) {
            break;
        }
    }

    const AudioCaptureStats stats = microphone.Stats();
    const AudioCaptureFormat format = microphone.Format();
    Log::Info(LogSandboxMicrophone,
              "Microphone loopback: {Backend} {Rate} Hz callback {Callback} frames, state {State}, "
              "captured {Captured} frames, overrun {Overrun}, underrun {Underrun}, drift discard "
              "{Drift}, non-finite {NonFinite}, max callback {MaxCallback} frames",
              microphone.BackendName(), format.sampleRate, format.callbackFrames,
              AudioCaptureStateName(microphone.State()), stats.capturedFrames, stats.overrunFrames,
              stats.underrunFrames, stats.driftDiscardFrames, stats.nonFiniteSamples,
              stats.maxCallbackFrames);
    const bool lost = microphone.State() == AudioCaptureState::Lost;
    microphone.Shutdown();
    device.Close();
    if (lost) {
        Log::Error(LogSandboxMicrophone, "Microphone loopback: the microphone was lost");
        return 1;
    }

    return stats.capturedFrames > 0 ? 0 : 1;
}

} // namespace

int RunMicrophoneLoopback(Allocator& allocator, ModuleLoader& modules, uint32 seconds) noexcept {
    AudioOutputBackendRegistry output;
    AudioCaptureBackendRegistry capture;
    if (auto registered = modules.Services().Register(output); !registered) {
        return MicrophoneFail("output registry registration", registered.Error());
    }

    if (auto registered = modules.Services().Register(capture); !registered) {
        (void)modules.Services().Unregister(output);
        return MicrophoneFail("capture registry registration", registered.Error());
    }

    const ModuleLoadReport started = modules.StartEngineGroup();
    int result = 1;
    if (started.IsOk()) {
        result = PlayMicrophone(allocator, output, capture, seconds);
        modules.ShutdownEngineGroup();
    } else {
        Log::Error(
            LogSandboxMicrophone, "Engine modules could not start: {Module} at {Stage}: {Message}",
            StringView(started.failed), StringView(started.stage), StringView(started.message));
    }

    (void)modules.Services().Unregister(capture);
    (void)modules.Services().Unregister(output);
    return result;
}

} // namespace sandbox
