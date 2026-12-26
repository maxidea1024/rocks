#include "ScriptDebugLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogRecord.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Platform/Fatal.h>
#include <ScriptDebug/ScriptDebugService.h>

namespace rocks {

namespace {

// 열려 있는 서비스다(게임 스레드 전용).
constinit ScriptDebugService* activeService = nullptr;

} // namespace

Result<void> ScriptDebugService::LogSink::Write(const LogEvent& event) noexcept {
    controller_.WriteLog(LogLevelName(event.level), event.category, event.message);
    return Result<void>::Success();
}

ScriptDebugService::ScriptDebugService(Allocator& allocator, ScriptDebugPump& pump) noexcept
    : controller_(allocator, pump), sink_(controller_) {
}

ScriptDebugService::~ScriptDebugService() noexcept {
    Close();
}

Result<void> ScriptDebugService::Open(StringView project, StringView kind) noexcept {
    if (activeService != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto opened = controller_.Open(project, kind); !opened) {
        return opened;
    }

    activeService = this;
    // 로그를 보내지 못해도 디버거는 쓸 수 있다.
    LogSystem* const logs = LogSystem::Installed();
    if (logs != nullptr) {
        if (auto added = logs->AddSink(sink_); added) {
            logs_ = logs;
        } else {
            Log::Warning(LogScriptDebug,
                         "The log is not sent to the script debugger because of {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    return Result<void>::Success();
}

void ScriptDebugService::Close() noexcept {
    if (activeService != this) {
        return;
    }

    if (sink_.IsAdded()) {
        if (auto removed = logs_->RemoveSink(sink_); !removed) {
            // 남겨 두면 로그 시스템이 사라진 객체를 부른다.
            platform::Fatal("The script debugger could not leave the log system");
        }
    }

    logs_ = nullptr;
    controller_.Close();
    activeService = nullptr;
}

ScriptDebugService* ScriptDebugService::Active() noexcept {
    return activeService;
}

} // namespace rocks
