#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>

// GraphView 시험의 로그 포착이다: Manual LogSystem에 붙여 Error·Warning 기록을 레벨과 템플릿으로
// 센다(실패 경로가 원인을 한 번 남기는지 본다 — 조용한 실패 금지).
//
// 사용 예:
//   GraphViewTestLogs logs;
//   LogInstallScope installed(logs.logs);
//   ...
//   CHECK(logs.Count(LogLevel::Error, "Template {Error}") == 1);
namespace rocks::editor::test {

// GraphView 로그 기록을 레벨·템플릿으로 센다.
class GraphViewLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = math::Min(event.messageTemplate.ByteCount(), TextBytes - 1);
            for (usize index = 0; index < bytes; ++index) {
                templates[count][index] = event.messageTemplate.Data()[index];
            }

            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, StringView text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && StringView(templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙인다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct GraphViewTestLogs {
    GraphViewTestLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    GraphViewLogCapture capture;
    LogSystem logs;
};

} // namespace rocks::editor::test
