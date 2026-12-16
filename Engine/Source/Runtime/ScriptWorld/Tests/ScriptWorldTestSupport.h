#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <ScriptWorld/ScriptSession.h>
#include <World/Subsystem.h>
#include <string.h>

// ScriptWorld 시험 공용 도우미다(ScriptWorldTests·ScriptWorldServiceTests·ScriptWorldEventTests):
// Warning 이상 로그 수집과 바깥 계층 창(ScriptSession 키).
namespace rocks::test::script_world {

// Warning 이상 기록을 모은다(조용한 실패·불필요한 경고가 없는지). 크기가 커서 정적 객체 하나를
// 시험마다 비워 쓴다.
class WarningCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level < LogLevel::Warning || count == MaxRecords) {
            return Result<void>::Success();
        }

        errors += event.level >= LogLevel::Error ? 1 : 0;

        char (&out)[TextBytes] = messages[count++];
        const usize bytes =
            event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
        memcpy(out, event.message.Data(), bytes);
        out[bytes] = 0;
        return Result<void>::Success();
    }

    bool Contains(StringView fragment) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (StringView(messages[index]).Find(fragment, StringComparison::CaseSensitive) !=
                StringView::NotFound) {
                return true;
            }
        }

        return false;
    }

    char messages[MaxRecords][TextBytes]{};
    // Warning 이상 기록 수다(Error 포함).
    uint32 count = 0;
    // 그 가운데 Error 이상 기록 수다.
    uint32 errors = 0;
};

inline WarningCapture CapturedWarnings;

// Manual 모드 LogSystem을 시작하고 CapturedWarnings를 붙인다(앞 시험이 버린 기록의 알림은 버리는
// 설치 하나로 먼저 소비한다).
struct StartedLogs {
    StartedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        CapturedWarnings.count = 0;
        CapturedWarnings.errors = 0;
        if (!logs.Start() || !logs.AddSink(CapturedWarnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    SystemAllocator allocator;
    LogSystem logs;
};

// 시험 동안 StartedLogs를 설치한다. Pump 뒤에 본다.
struct Logs : StartedLogs {
    Logs() noexcept : installed(logs) {
    }

    // Warning 이상 기록 수다(Error 포함).
    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return CapturedWarnings.count;
    }

    // Error 이상 기록 수다.
    uint32 Errors() noexcept {
        (void)logs.Pump();
        return CapturedWarnings.errors;
    }

    bool Contains(StringView fragment) noexcept {
        (void)logs.Pump();
        return CapturedWarnings.Contains(fragment);
    }

    LogInstallScope installed;
};

// 바깥 계층 창: ScriptSession 키에 context(session)를 돌려준다.
inline void* FindSession(const void* context, SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? const_cast<void*>(context) : nullptr;
}

} // namespace rocks::test::script_world
