#include "TryoutPlayers.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellTryoutSession.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <PlatformWindow/Window.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 자리를 모르는 창의 설정 값이다(TryoutPlaySettings::newWindowPosition).
constexpr IntVec2 UnknownWindowPosition{-1, -1};

} // namespace

TryoutPlayers::TryoutPlayers(Allocator& allocator, const TryoutPlayerServices& services) noexcept
    : allocator_(allocator), services_(services), primary_(allocator, services),
      others_(allocator) {
}

TryoutPlayers::~TryoutPlayers() noexcept = default;

Result<void> TryoutPlayers::Reserve(int32 count) noexcept {
    while (static_cast<int32>(others_.Size()) + 1 < count) {
        auto made = UniquePtr<TryoutPlayer>::TryMake(allocator_, allocator_, services_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        Optional<IntVec2>* const position = &positions_[others_.Size() + 1];
        const TryoutGameWindow* const window = &made.Value()->Window();
        made.Value()->SetWindowClosed(Delegate<void(const TryoutWindowPlacement&)>::CreateLambda(
            [position, window](const TryoutWindowPlacement& last) noexcept {
                if (!window->WantedPosition() || *window->WantedPosition() != last.position) {
                    *position = last.position;
                }
            }));
        if (auto added = others_.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

TryoutPlayerStart TryoutPlayers::StartOf(const TryoutPlayersStart& start, int32 index,
                                         const Optional<TryoutWindowPlacement>& previous) noexcept {
    const TryoutPlayerStart& first = start.first;
    TryoutPlayerStart one;
    one.sessionId = nextSessionId_++;
    one.mapName = first.mapName;
    one.play = first.play;
    one.packages = first.packages;
    // 여럿이면 마지막 플레이어가 창이 모두 열린 뒤에 받는다(ActivateLast).
    one.play.gameGetsMouseControl = first.play.gameGetsMouseControl && start.count < 2;
    one.fixedFrameDeltaSeconds = first.fixedFrameDeltaSeconds;
    one.commands = first.commands;
    one.screen = first.screen;
    one.knownSources = first.knownSources;
    if (start.title.IsBound()) {
        one.windowTitle = start.title.Execute(index);
    }

    if (index == 0) {
        one.simulate = first.simulate;
        one.newWindow = first.newWindow;
        one.notifySparks = first.notifySparks;
        one.notifyState = first.notifyState;
        return one;
    }

    one.debugsScripts = false;
    one.newWindow = start.windows;
    // 레벨 viewport의 자리는 주 플레이어의 것이다.
    one.screen.viewports = nullptr;
    one.besidePrevious = true;
    one.previousWindow = previous;
    one.play.centerNewWindow = false;
    one.play.newWindowWidth = first.play.playerWindowWidth;
    one.play.newWindowHeight = first.play.playerWindowHeight;
    const Optional<IntVec2>& position = positions_[index];
    one.play.newWindowPosition = position ? *position : UnknownWindowPosition;
    return one;
}

Result<void> TryoutPlayers::Start(TryoutPlayersStart&& start, TryoutLevelBody&& body) noexcept {
    if (HasSession()) {
        Log::Error(LogEditorFramework, "Play is ignored: a Tryout session is still running");
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const int32 count = math::Clamp(start.count, 1, TryoutMaxPlayers);
    count_ = 0;
    activating_ = nullptr;
    routesGamepads_ = count > 1 && start.first.play.routeGamepadToSecondPlayer;
    Result<void> started = Reserve(count);
    if (!started) {
        Log::Error(LogEditorFramework, "The Tryout players could not be made ({Error})",
                   ErrorCodeName(started.Error()));
        return started;
    }

    Optional<TryoutWindowPlacement> previous;
    for (int32 index = 0; index < count && started; ++index) {
        // 마지막 플레이어가 원본을 받는다.
        TryoutLevelBody copy(allocator_);
        TryoutLevelBody* own = &body;
        if (index + 1 < count) {
            own = &copy;
            started = CopyTryoutLevelBody(body, copy);
            if (!started) {
                Log::Error(LogEditorFramework,
                           "The level could not be copied for Tryout player {Index} ({Error})",
                           index, ErrorCodeName(started.Error()));
                break;
            }
        }

        TryoutPlayer& player = At(index);
        ++count_;
        started = player.Start(StartOf(start, index, previous), Move(*own));
        if (const Optional<TryoutWindowPlacement> place = player.Window().RequestedPlacement();
            place) {
            previous = place;
        }
    }

    if (!started) {
        RequestStop();
        return started;
    }

    if (count > 1) {
        activating_ = start.windows;
        raisedLast_ = false;
        focusesLast_ = start.first.play.gameGetsMouseControl;
    }

    return started;
}

void TryoutPlayers::RequestStop() noexcept {
    activating_ = nullptr;
    for (int32 index = 0; index < count_; ++index) {
        At(index).RequestStop();
    }
}

void TryoutPlayers::LeaveEndingGames() noexcept {
    bool ending = false;
    for (int32 index = 0; index < count_; ++index) {
        // 프레임 안에서 실패한 게임은 세션이 이미 없다.
        ending = ending || At(index).IsEnding() || !At(index).HasSession();
    }

    if (!ending) {
        return;
    }

    RequestStop();
    for (int32 index = 0; index < count_; ++index) {
        At(index).LeaveEndingGame();
    }
}

void TryoutPlayers::RouteGamepads() noexcept {
    int32 focused = -1;
    for (int32 index = 0; index < count_ && routesGamepads_; ++index) {
        if (const TryoutGameScreen* const screen = At(index).Screen();
            screen != nullptr && screen->Input().IsFocused()) {
            focused = index;
        }
    }

    int32 next = -1;
    for (int32 step = 1; step < count_ && focused >= 0 && next < 0; ++step) {
        // 조종을 놓은 게임은 입력을 쓰지 않는다.
        const int32 index = (focused + step) % count_;
        if (At(index).IsRunning() && !At(index).IsEjected()) {
            next = index;
        }
    }

    // 받지 않을 게임이 먼저 진동을 끈다.
    for (int32 index = 0; index < count_; ++index) {
        if (TryoutGameScreen* const screen = At(index).Screen();
            screen != nullptr && index != next) {
            screen->Input().SetGamepads(next < 0 ? TryoutGamepads::WithFocus
                                                 : TryoutGamepads::Never);
        }
    }

    if (next >= 0) {
        if (TryoutGameScreen* const screen = At(next).Screen(); screen != nullptr) {
            screen->Input().SetGamepads(TryoutGamepads::Always);
        }
    }
}

void TryoutPlayers::Step() noexcept {
    RouteGamepads();
    for (int32 index = 0; index < count_; ++index) {
        At(index).Step();
    }

    ActivateLast();
}

void TryoutPlayers::ActivateLast() noexcept {
    if (activating_ == nullptr) {
        return;
    }

    for (int32 index = 0; index < count_; ++index) {
        if (At(index).Window().IsOpen() && !At(index).Window().IsShown()) {
            return;
        }
    }

    TryoutPlayer& last = At(count_ - 1);
    if (!raisedLast_) {
        raisedLast_ = true;
        if (last.Window().IsOpen() && !activating_->AreWindowsHidden()) {
            last.Window().Window()->NativeWindow().ShowAndActivate();
        }

        // 창이 앞뒤로 바뀐 알림은 다음 프레임이 되기 전에 처리된다. 지금 준 초점은 그 알림이 지울
        // 수 있다.
        return;
    }

    activating_ = nullptr;
    if (TryoutGameScreen* const screen = last.Screen(); screen != nullptr && focusesLast_) {
        screen->Input().FocusGameWhenShown();
    }
}

void TryoutPlayers::Finish() noexcept {
    activating_ = nullptr;
    for (int32 index = 0; index < count_; ++index) {
        At(index).Finish();
    }
}

void TryoutPlayers::SetPaused(bool paused) noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (TryoutPlayer& player = At(index); player.IsRunning() && player.IsPaused() != paused) {
            player.SetPaused(paused, index == 0);
        }
    }
}

void TryoutPlayers::AdvanceFrame() noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (At(index).IsPaused()) {
            At(index).AdvanceFrame();
        }
    }
}

void TryoutPlayers::FollowWorlds() noexcept {
    for (int32 index = 0; index < count_; ++index) {
        At(index).FollowWorld();
    }
}

Result<void> TryoutPlayers::RunInEverySession(
    const Delegate<void(Engine&, const ShellTryoutSession&)>& run) noexcept {
    bool reached = false;
    for (int32 index = 0; index < count_; ++index) {
        const TryoutPlayer& player = At(index);
        const ShellTryoutSession session{.id = player.SessionId(),
                                         .player = index,
                                         .playerCount = count_,
                                         .isPaused = player.IsPaused()};
        Result<void> ran = At(index).RunInSession(Delegate<void(Engine&)>::CreateLambda(
            [&run, &session](Engine& engine) noexcept { run.Execute(engine, session); }));
        if (!ran && ran.Error() != ErrorCode::NotReady) {
            return ran;
        }

        reached = reached || ran.IsOk();
    }

    return reached ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
}

bool TryoutPlayers::HasSession() const noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (At(index).HasSession()) {
            return true;
        }
    }

    return false;
}

bool TryoutPlayers::IsRunning() const noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (At(index).IsRunning()) {
            return true;
        }
    }

    return false;
}

bool TryoutPlayers::IsPaused() const noexcept {
    bool paused = false;
    for (int32 index = 0; index < count_; ++index) {
        if (!At(index).IsRunning()) {
            continue;
        }

        if (!At(index).IsPaused()) {
            return false;
        }

        paused = true;
    }

    return paused;
}

bool TryoutPlayers::UsesExtension(uint64 extension) const noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (At(index).UsesExtension(extension)) {
            return true;
        }
    }

    return false;
}

void TryoutPlayers::ReleaseInput() noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (TryoutGameScreen* const screen = At(index).Screen(); screen != nullptr) {
            screen->Input().ReleaseToEditor();
        }
    }
}

void TryoutPlayers::SetSuspended(bool suspended) noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (TryoutGameScreen* const screen = At(index).Screen(); screen != nullptr) {
            screen->Input().SetSuspended(suspended);
        }
    }
}

void TryoutPlayers::DrawUi(ui::UiWindow& window, ui::UiDrawBuffer& buffer,
                           uint64 fontRevision) noexcept {
    for (int32 index = 0; index < count_; ++index) {
        At(index).DrawUi(window, buffer, fontRevision);
    }
}

void TryoutPlayers::NoteTexturesUploaded(uint64 beforeUpload) noexcept {
    for (int32 index = 0; index < count_; ++index) {
        if (TryoutGameScreen* const screen = At(index).Screen(); screen != nullptr) {
            screen->NoteTexturesUploaded(beforeUpload);
        }
    }
}

TryoutPlayer* TryoutPlayers::FindByWindow(const ui::UiWindow& window) noexcept {
    // 닫는 중인 창은 다음 시작 뒤에도 남을 수 있어 만든 플레이어를 모두 본다.
    if (primary_.Window().Window() == &window) {
        return &primary_;
    }

    for (const UniquePtr<TryoutPlayer>& other : others_) {
        if (other->Window().Window() == &window) {
            return other.Get();
        }
    }

    return nullptr;
}

void TryoutPlayers::DetachWindows() noexcept {
    activating_ = nullptr;
    primary_.Window().Detach();
    for (const UniquePtr<TryoutPlayer>& other : others_) {
        other->Window().Detach();
    }
}

} // namespace rocks::editor
