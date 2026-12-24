#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TryoutAudio.h"

#include "EditorAudioLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AudioEngineSubsystem.h>

namespace rocks::editor {

namespace {

// 셸 설정의 게임 소리 켜짐이다. 설정 문맥이나 절이 없으면 기본값이다.
bool GameSoundEnabled(const ShellExtensions& extensions) noexcept {
    const config::ConfigContext* config = extensions.EngineContext().settings;
    const void* found =
        config != nullptr ? config->FindSettings(GeneratedType<TryoutPlaySettings>::Id()) : nullptr;
    return found != nullptr ? static_cast<const TryoutPlaySettings*>(found)->enableGameSound
                            : TryoutPlaySettings{}.enableGameSound;
}

} // namespace

Result<void> TryoutAudio::Register(ShellExtensions& extensions, const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto token = extensions.RegisterTryoutExtension(
        {.owner = "EditorAudio",
         .subsystem = AudioEngineSubsystemType(),
         .started = Delegate<void(Engine&)>::CreateLambda(
             [this](Engine& engine) noexcept { OnStarted(engine); }),
         .ending = Delegate<void(Engine&)>::CreateLambda(
             [this](Engine& engine) noexcept { OnEnding(engine); }),
         .lease = lease});
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    token_ = Move(token.Value());
    extensions_ = &extensions;
    return Result<void>::Success();
}

void TryoutAudio::Release() noexcept {
    token_.Reset();
    // Tryout 프레임 안에서 놓으면 ending이 오지 않는다.
    audio_ = nullptr;
    engine_ = nullptr;
    extensions_ = nullptr;
}

void TryoutAudio::SetForeground(bool foreground) noexcept {
    foreground_ = foreground;
    if (audio_ != nullptr) {
        audio_->SetApplicationForeground(foreground);
    }
}

void TryoutAudio::OnStarted(Engine& engine) noexcept {
    audio_ = engine.GetSubsystem<AudioEngineSubsystem>();
    if (audio_ == nullptr) {
        // 만들지 못한 까닭은 Engine이 기록했다.
        return;
    }

    engine_ = &engine;
    ++sessionSerial_;

    audio_->SetApplicationForeground(foreground_);
    if (!GameSoundEnabled(*extensions_)) {
        // 0은 늘 받는 값이다.
        (void)audio_->SetTransientMasterVolume(0.0f);
        Log::Info(LogEditorAudio, "Tryout runs without game sound (Enable Game Sound is off)");
    }

    if (started_.IsBound()) {
        started_.Execute(*audio_);
    }
}

void TryoutAudio::OnEnding(Engine&) noexcept {
    audio_ = nullptr;
    engine_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
