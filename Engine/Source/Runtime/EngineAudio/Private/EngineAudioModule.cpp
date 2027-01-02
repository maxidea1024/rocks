#include "AudioTrace.h"
#include "VoiceChatSettings.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <TraceCapture/TraceSession.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <EngineAudio/EngineAudio.module.generated.h>
#include <EngineAudio/EngineAudioTypes.h>

// EngineAudio 모듈 수명 객체와 설정·타입 등록이다(Docs/Design/AudioSystem 3.35.1절). 리플렉션
// 타입은 엔진의 모듈 타입 등록기가 등록하고, audio.* 설정은 HostSettings가 설정 파일을 읽기 전에
// 모든 모듈의 RegisterSettings를 부를 때 등록한다. 시작 때 오디오 World Subsystem을 World
// catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135).
namespace rocks {

namespace {

inline constexpr LogCategory LogEngineAudioModule{"EngineAudioModule"};

class EngineAudioModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        auto registered = RegisterEngineAudioSettings(context);
        if (registered) {
            registered = RegisterControlMixProfileSettings(context);
        }

        return registered ? engine_audio_detail::RegisterVoiceSettings(context) : Move(registered);
    }

    // 오디오 World Subsystem을 World catalog에 올리고(40장 ERD135), 실행 중인 trace 세션에 audio
    // 채널·형을 올린다(3.49.2절 — RenderBase GPU trace와 같은 규칙).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {AudioWorldSubsystem::Type(),
                                                   SubtitleWorldSubsystem::Type()};
        if (auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(),
                                        "EngineAudio", Span<const WorldSubsystemType>(types));
            !offered) {
            return offered;
        }

        TraceSession* session = context.Services().Find<TraceSession>();
        if (session == nullptr || !session->IsRunning()) {
            return Result<void>::Success();
        }

        if (auto registered = RegisterAudioTraceTypes(*session); !registered) {
            Log::Warning(LogEngineAudioModule, "Audio trace types could not be registered: {Error}",
                         ErrorCodeName(registered.Error()));
            return Result<void>::Success();
        }

        // 등록한 동안 모듈 lease를 쥔다(채널·형 객체가 이 모듈의 정적 데이터다 — RenderBase와
        // 같은 규칙).
        session_ = session;
        lease_ = context.Lease();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (session_ != nullptr && session_->IsRunning()) {
            if (auto unregistered = UnregisterAudioTraceTypes(*session_); !unregistered) {
                Log::Warning(LogEngineAudioModule,
                             "Audio trace types could not be unregistered: {Error}",
                             ErrorCodeName(unregistered.Error()));
            }
        }

        session_ = nullptr;
        lease_.Reset();
        offer_.Withdraw();
    }

private:
    TraceSession* session_ = nullptr;
    ModuleLease lease_;
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterEngineAudioTypes(ModuleRegistration& registration) noexcept {
    return generated::EngineAudio::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::EngineAudioModule, EngineAudio)
