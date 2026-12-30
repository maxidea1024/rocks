#include "ShellSparksDebug.h"

#include "ShellSparksPlayControls.h"
#include "ShellToolBar.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Clock.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 이어 간 뒤 알림을 남겨 두는 시간이다. 매 프레임 걸리는 breakpoint에서 continue를 되풀이해도
// 알림이 깜박이지 않는다.
constexpr uint64 NoticeLingerNanoseconds = 250'000'000;

// 셸 설정에 묶고 fn을 부른다.
template <class Fn>
void InShellSettings(const config::ConfigContext* settings, Fn&& fn) noexcept {
    if (settings == nullptr) {
        fn();
        return;
    }

    const cvar::SnapshotBinding shell{settings->Acquire()};
    fn();
}

} // namespace

// ---- 기다림 ----

void ShellSparksDebug::WindowPump::Stopped(const ScriptDebugStop& stop) noexcept {
    owner_.OnStopped(stop);
}

void ShellSparksDebug::WindowPump::Resumed(uint64 stoppedNanoseconds) noexcept {
    ScriptDebugWindowPump::Resumed(stoppedNanoseconds);
    owner_.OnResumed();
}

bool ShellSparksDebug::WindowPump::IsQuitting() noexcept {
    // 창이 없으면(셸이 끝나는 중) 사람이 이어 가게 할 수 없다.
    const ui::UiWindow* const primary =
        owner_.windows_ != nullptr ? owner_.windows_->Primary() : nullptr;
    // 모달이 막은 창의 닫기 요청은 이어 간 뒤 거절된다. 그것으로 디버거를 떼지 않는다.
    return primary == nullptr || (primary->NativeWindow().IsCloseRequested() &&
                                  !owner_.windows_->IsInputBlocked(*primary));
}

void ShellSparksDebug::WindowPump::Idle() noexcept {
    owner_.DrawStopped();
}

// ---- 셸 쪽 ----

ShellSparksDebug::ShellSparksDebug(Allocator& allocator, EditorNotifications& notifications,
                                   const config::ConfigContext* settings) noexcept
    : settings_(settings), notice_(allocator, notifications), pump_(*this),
      service_(allocator, pump_) {
}

void ShellSparksDebug::Open(StringView projectName) noexcept {
    if (auto opened = service_.Open(projectName, "Strata"); !opened) {
        Log::Warning(LogEditorFramework,
                     "Sparks scripts cannot be debugged in Tryout: the debug channel could not be "
                     "opened ({Error})",
                     ErrorCodeName(opened.Error()));
        return;
    }

    open_ = true;
}

void ShellSparksDebug::Tick() noexcept {
    if (open_) {
        service_.Controller().Poll();
    }

    if (!stopped_ && notice_.Shown() &&
        platform::MonotonicNanoseconds() - resumedAt_ >= NoticeLingerNanoseconds) {
        notice_.Hide();
    }
}

StoppedControl ShellSparksDebug::ControlAt(const ui::Element& element) const noexcept {
    const ui::ToolBar* const bar = toolBar_ != nullptr ? toolBar_->Main() : nullptr;
    const StoppedControl control =
        bar != nullptr ? FindStoppedControl(*bar, element) : StoppedControl::None;
    return control != StoppedControl::None ? control : notice_.ControlAt(element);
}

void ShellSparksDebug::Run(StoppedControl control) noexcept {
    if (control == StoppedControl::Resume) {
        Continue();
    } else if (control == StoppedControl::Stop && stopAction_.IsBound()) {
        stopAction_.Execute();
    } else if (control == StoppedControl::Stop) {
        Abandon();
    }
}

void ShellSparksDebug::OnStopped(const ScriptDebugStop& stop) noexcept {
    stopped_ = true;
    noted_ = false;
    stop_ = stop;
    InShellSettings(settings_, [this]() noexcept {
        if (stopChanged_.IsBound()) {
            stopChanged_.Execute(true);
        }

        if (windows_ == nullptr) {
            return;
        }

        windows_->HoldFrames(
            {.find = Delegate<uint32(ui::UiWindow&, const ui::Element&)>::CreateLambda(
                 [this](ui::UiWindow&, const ui::Element& element) noexcept {
                     return static_cast<uint32>(ControlAt(element));
                 }),
             .run = Delegate<void(uint32)>::CreateLambda(
                 [this](uint32 action) noexcept { Run(static_cast<StoppedControl>(action)); })});
    });
}

void ShellSparksDebug::OnResumed() noexcept {
    stopped_ = false;
    stop_ = {};
    resumedAt_ = platform::MonotonicNanoseconds();
    InShellSettings(settings_, [this]() noexcept {
        if (windows_ != nullptr) {
            windows_->ReleaseFrames();
        }

        if (stopChanged_.IsBound()) {
            stopChanged_.Execute(false);
        }
    });
}

void ShellSparksDebug::DrawStopped() noexcept {
    if (windows_ == nullptr || !windows_->CanDrawHeldFrame()) {
        return;
    }

    InShellSettings(settings_, [this]() noexcept {
        if (!noted_) {
            noted_ = true;
            notice_.Show(stop_);
        }

        // 실패한 뒤에는 이 정지 동안 다시 그리지 않으므로 한 번만 남는다.
        if (auto drawn = windows_->DrawHeldFrame(); !drawn) {
            Log::Warning(LogEditorFramework,
                         "The editor cannot be drawn while the Sparks script is stopped ({Error})",
                         ErrorCodeName(drawn.Error()));
        }
    });
}

} // namespace rocks::editor
