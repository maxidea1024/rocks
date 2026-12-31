#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TryoutAudio.h"

#include "EditorAudioLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EngineAudio/AudioEngineSubsystem.h>

namespace rocks::editor {

namespace {

// 셸의 Tryout 설정이다. 설정 문맥이나 절이 없으면 기본값이다.
TryoutPlaySettings ReadPlaySettings(const ShellExtensions& extensions) noexcept {
    const config::ConfigContext* config = extensions.EngineContext().settings;
    const void* found =
        config != nullptr ? config->FindSettings(GeneratedType<TryoutPlaySettings>::Id()) : nullptr;
    return found != nullptr ? *static_cast<const TryoutPlaySettings*>(found) : TryoutPlaySettings{};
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
    for (Game& game : games_) {
        game = {};
    }

    started_ = 0;
    extensions_ = nullptr;
}

AudioEngineSubsystem* TryoutAudio::AudioOf(const Engine& engine) const noexcept {
    for (const Game& game : games_) {
        if (game.engine == &engine) {
            return game.audio;
        }
    }

    return nullptr;
}

AudioEngineSubsystem* TryoutAudio::AnyAudio() const noexcept {
    for (const Game& game : games_) {
        if (game.audio != nullptr) {
            return game.audio;
        }
    }

    return nullptr;
}

void TryoutAudio::SetForeground(bool foreground) noexcept {
    foreground_ = foreground;
    for (const Game& game : games_) {
        if (game.audio != nullptr) {
            game.audio->SetApplicationForeground(foreground);
        }
    }
}

Result<void> TryoutAudio::SetVolume(float volume, bool muted) noexcept {
    // NaN도 거부한다.
    if (!(volume >= 0.0f && volume <= 1.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ShellTryoutHost* host = extensions_ != nullptr ? extensions_->Tryout() : nullptr;
    if (AnyAudio() == nullptr || host == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto ran =
        host->RunInEverySession(Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
            [this, volume, muted](Engine& engine, const ShellTryoutSession&) noexcept {
                for (const Game& game : games_) {
                    if (game.engine == &engine) {
                        ApplyVolume(game, volume, muted);
                    }
                }
            }));
    if (ran) {
        volume_ = volume;
        muted_ = muted;
    }

    return ran;
}

void TryoutAudio::ApplyVolume(const Game& game, float volume, bool muted) const noexcept {
    if (game.audio == nullptr) {
        return;
    }

    const bool silent = muted || (solo_ && &game != &games_[0]);
    // SetVolume이 범위를 확인했다. 0은 늘 받는 값이다.
    (void)game.audio->SetTransientMasterVolume(silent ? 0.0f : volume);
}

void TryoutAudio::OnStarted(Engine& engine) noexcept {
    if (started_ == TryoutMaxPlayers) {
        // 셸이 그보다 많이 시작하지 않는다.
        return;
    }

    if (started_ == 0) {
        const TryoutPlaySettings settings = ReadPlaySettings(*extensions_);
        ++sessionSerial_;
        volume_ = 1.0f;
        muted_ = !settings.enableGameSound;
        solo_ = settings.soloAudioInFirstPlayer;
        if (muted_) {
            Log::Info(LogEditorAudio, "Tryout runs without game sound (Enable Game Sound is off)");
        }
    }

    // 만들지 못한 게임도 자리를 갖는다. 까닭은 Engine이 기록했다.
    Game& game = games_[started_++];
    game = {.engine = &engine, .audio = engine.GetSubsystem<AudioEngineSubsystem>()};
    if (game.audio == nullptr) {
        return;
    }

    game.audio->SetApplicationForeground(foreground_);
    ApplyVolume(game, volume_, muted_);
    if (startHandler_.IsBound()) {
        startHandler_.Execute(*game.audio);
    }
}

void TryoutAudio::OnEnding(Engine& engine) noexcept {
    bool running = false;
    for (Game& game : games_) {
        if (game.engine == &engine) {
            game = {};
        }

        running = running || game.engine != nullptr;
    }

    if (!running) {
        started_ = 0;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
