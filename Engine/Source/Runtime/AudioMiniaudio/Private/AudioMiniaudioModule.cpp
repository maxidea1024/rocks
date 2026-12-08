#include <AudioMiniaudio/MiniaudioCapture.h>
#include <AudioMiniaudio/MiniaudioOutput.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::audio {

namespace {

constexpr LogCategory LogAudioMiniaudio{"AudioMiniaudio"};

// AudioMiniaudio 모듈의 수명 객체다(Docs/Design/AudioSystem 3.34.4·3.57.45.7절,
// Docs/Design/ModuleLoader 3.12절). 호스트가
// AudioOutputBackendRegistry·AudioCaptureBackendRegistry를 서비스로 올렸으면 miniaudio
// factory(입력은 플랫폼 권한 API도)를 넣고 Shutdown에서 자기 것일 때만 뺀다. 서비스가 없으면(장치를
// 쓰지 않는 호스트) 그 쪽은 아무 일도 하지 않는다. backend vtable과 장치 콜백이 이 모듈 코드라 실행
// 중 해제를 거부한다(그래서 registry를 비운 뒤에도 이미 열린 stream의 backend는 안전하다 — 새
// 열기만 막힌다).
class AudioMiniaudioModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (AudioOutputBackendRegistry* registry =
                context.Services().Find<AudioOutputBackendRegistry>()) {
            if (RegisterMiniaudioOutput(*registry)) {
                registry_ = registry;
            } else {
                Log::Info(LogAudioMiniaudio, "An audio output backend is already registered; the "
                                             "miniaudio backend stays idle");
            }
        }

        if (AudioCaptureBackendRegistry* capture =
                context.Services().Find<AudioCaptureBackendRegistry>()) {
            if (RegisterMiniaudioCapture(*capture)) {
                captureRegistry_ = capture;
            } else {
                Log::Info(LogAudioMiniaudio, "An audio capture backend is already registered; the "
                                             "miniaudio capture backend stays idle");
            }
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (captureRegistry_ != nullptr) {
            UnregisterMiniaudioCapture(*captureRegistry_);
            captureRegistry_ = nullptr;
        }

        if (registry_ != nullptr) {
            UnregisterMiniaudioOutput(*registry_);
            registry_ = nullptr;
        }
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    AudioOutputBackendRegistry* registry_ = nullptr;
    AudioCaptureBackendRegistry* captureRegistry_ = nullptr;
};

} // namespace

} // namespace rocks::audio

ROCKS_IMPLEMENT_MODULE(rocks::audio::AudioMiniaudioModule, AudioMiniaudio)
