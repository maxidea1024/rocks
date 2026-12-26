#pragma once

#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ScriptDebug/ScriptDebugController.h>
#include <ScriptDebug/ScriptDebugPump.h>

namespace rocks {

class LogSystem;

// 프로그램 하나가 디버거에 열어 두는 자리다(Docs/Design/SparksDebugger.ko.md 5절, DB4). 채널과
// 요청 처리(ScriptDebugController)를 가지고, 로그를 디버거의 출력 창에도 보낸다. 프로세스에 하나다:
// 편집기는 시작할 때 자기 펌프로 만들고, 게임은 ScriptDebugSubsystem이 만든다.
//
// 사용 예(편집기):
//   EditorDebugPump pump;                       // 창 메시지를 처리하며 기다린다
//   ScriptDebugService debugging(allocator, pump);
//   if (auto opened = debugging.Open("Castle", "Strata"); !opened) { ... } // 디버거 없이 계속한다
//   ...
//   debugging.Controller().Poll();              // 프레임마다
//   debugging.Close();                          // 로그를 내리기 전에
//
// 스레드: 게임 스레드 전용이다.
class ROCKS_SCRIPTDEBUG_API ScriptDebugService final {
public:
    // pump는 이 객체보다 오래 산다.
    ScriptDebugService(Allocator& allocator, ScriptDebugPump& pump) noexcept;
    // 닫는다.
    ~ScriptDebugService() noexcept;
    ScriptDebugService(const ScriptDebugService&) = delete;
    ScriptDebugService& operator=(const ScriptDebugService&) = delete;

    // 채널을 열고 이 프로세스의 서비스가 된다. project와 kind는 디버거가 프로그램을 고를 때 보이는
    // 이름이다. 실패(닫힌 채로 남는다): 다른 서비스가 이미 있으면 AlreadyExists,
    // ScriptDebugController::Open의 오류.
    Result<void> Open(StringView project, StringView kind) noexcept;
    void Close() noexcept;

    ScriptDebugController& Controller() noexcept {
        return controller_;
    }

    // 열려 있는 이 프로세스의 서비스다(없으면 nullptr).
    static ScriptDebugService* Active() noexcept;

private:
    class LogSink final : public RuntimeLogSink {
    public:
        explicit LogSink(ScriptDebugController& controller) noexcept : controller_(controller) {
        }

        Result<void> Write(const LogEvent& event) noexcept override;

    private:
        ScriptDebugController& controller_;
    };

    ScriptDebugController controller_;
    LogSink sink_;
    LogSystem* logs_ = nullptr; // sink_를 붙인 곳
};

} // namespace rocks
