#pragma once

#include "ShellSparksStopNotice.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <ScriptDebug/ScriptDebugService.h>
#include <ScriptDebug/ScriptDebugWindowPump.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Element;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellToolBar;

// 셸이 도는 동안 열어 두는 Sparks 디버거 채널이다(Docs/Design/SparksDebugger.ko.md 5.3절). VS
// Code는 Tryout을 시작하기 전에도 Strata에 붙어 breakpoint를 걸 수 있고, Tryout의
// ScriptDebugSubsystem이 세션마다 스크립트를 이 서비스에 묶고 푼다.
//
// 스크립트가 멈춰 있는 동안(7절 DB-D18) 창을 계속 그리고 멈춘 자리를 알림으로 보인다. 누를 수 있는
// 것은 주 툴바와 알림의 Resume·Stop뿐이다. 셸 프레임의 나머지 일은 돌지 않는다.
//
// 사용 예(RunShell):
//   ShellSparksDebug sparksDebug(allocator, notifications, args.settings);
//   sparksDebug.Open(args.projectName);     // 사람이 쓰는 실행에서만
//   ShellTryout tryout(...);                // 뒤에 만들어 먼저 부순다
//   tryout.SetSparksDebug(&sparksDebug);
//   sparksDebug.SetWindows(&windows);       // 창이 살아 있는 동안
//   sparksDebug.SetToolBar(&toolBar);       // 툴바가 살아 있는 동안
//   ... 프레임 갱신: sparksDebug.Tick();
//
// UI 스레드(Tryout의 게임 스레드) 전용이다. notifications와 settings는 이 객체보다 오래 산다.
class ShellSparksDebug final {
public:
    // settings는 셸 설정 문맥이다(없으면 null). 스크립트는 Tryout 설정에 묶인 채 멈추므로 창은 이
    // 문맥에 다시 묶고 그린다.
    ShellSparksDebug(Allocator& allocator, EditorNotifications& notifications,
                     const config::ConfigContext* settings) noexcept;
    ShellSparksDebug(const ShellSparksDebug&) = delete;
    ShellSparksDebug& operator=(const ShellSparksDebug&) = delete;

    // 채널을 연다. 열지 못하면 Warning을 남기고 디버거 없이 계속한다.
    void Open(StringView projectName) noexcept;
    bool IsOpen() const noexcept {
        return open_;
    }

    // 멈춰 있는 동안 살려 둘 창들이다(null이면 없음). 멈춰 있을 때 바꾸지 않는다.
    void SetWindows(ui::UiWindowSet* windows) noexcept {
        windows_ = windows;
    }

    // Resume·Stop 단추가 있는 주 툴바다(null이면 없음).
    void SetToolBar(const ShellToolBar* toolBar) noexcept {
        toolBar_ = toolBar;
    }

    // 멈춘 동안의 Stop이 부를 동작이다(Tryout Stop). 비우면 멈춘 실행만 이어 간다.
    void SetStopAction(Delegate<void()>&& action) noexcept {
        stopAction_ = Move(action);
    }

    // 스크립트가 멈추면 참으로, 이어 가면 거짓으로 부른다(Tryout이 게임이 잡은 마우스를 돌려주고
    // 다시 잡는다). 멈춘 자리에서 바로 부르므로 게임 코드를 부르지 않는다. 비우면 떼는 것이다.
    void SetStopChanged(Delegate<void(bool stopped)>&& changed) noexcept {
        stopChanged_ = Move(changed);
    }

    // Tryout이 돌지 않는 프레임에도 붙은 디버거의 요청에 답하고, 이어 간 뒤의 알림을 지운다(셸
    // 프레임마다).
    void Tick() noexcept;

    // 스크립트가 멈춰 있거나 디버거가 시작하라고 하기를 기다리는지다. 이 사이에는 셸 프레임이 돌지
    // 않으므로, 참을 보는 것은 멈춘 창의 단추와 배치뿐이다.
    bool IsStopped() const noexcept {
        return stopped_;
    }

    // 디버거의 요청 없이 이어 간다(breakpoint는 그대로).
    void Continue() noexcept {
        service_.Controller().Continue();
    }

    // 이 Tryout 동안 다시 멈추지 않게 하고 이어 간다(Tryout Stop).
    void Abandon() noexcept {
        service_.Controller().Abandon();
    }

    // 멈춘 동안의 기다림이다(시험·self-test가 정지를 흉내 낸다).
    ScriptDebugPump& Pump() noexcept {
        return pump_;
    }

    const ShellSparksStopNotice& Notice() const noexcept {
        return notice_;
    }

    // 멈춘 창을 한 번 그린다. 기다리는 동안 되풀이하는 일이다(self-test는 정지를 흉내 낸 자리에서
    // 직접 부른다). 그릴 수 없는 자리에서 멈췄으면 할 일이 없다.
    void DrawStopped() noexcept;

private:
    class WindowPump final : public ScriptDebugWindowPump {
    public:
        explicit WindowPump(ShellSparksDebug& owner) noexcept : owner_(owner) {
        }

        void Stopped(const ScriptDebugStop& stop) noexcept override;
        void Resumed(uint64 stoppedNanoseconds) noexcept override;

    protected:
        bool IsQuitting() noexcept override;
        void Idle() noexcept override;

    private:
        ShellSparksDebug& owner_;
    };

    void OnStopped(const ScriptDebugStop& stop) noexcept;
    void OnResumed() noexcept;
    // 멈춘 동안 이 요소를 누르면 할 일이다.
    StoppedControl ControlAt(const ui::Element& element) const noexcept;
    void Run(StoppedControl control) noexcept;

    const config::ConfigContext* settings_ = nullptr;
    ui::UiWindowSet* windows_ = nullptr;
    const ShellToolBar* toolBar_ = nullptr;
    Delegate<void()> stopAction_;
    Delegate<void(bool stopped)> stopChanged_;
    ShellSparksStopNotice notice_;
    // 지금 정지의 자리다(글자는 이어 갈 때까지만 산다).
    ScriptDebugStop stop_;
    bool stopped_ = false;
    // 지금 정지를 알림에 적었다. 바로 이어 가는 step은 알림을 만들지 않는다.
    bool noted_ = false;
    uint64 resumedAt_ = 0;
    bool open_ = false;
    WindowPump pump_;
    ScriptDebugService service_;
};

} // namespace rocks::editor
