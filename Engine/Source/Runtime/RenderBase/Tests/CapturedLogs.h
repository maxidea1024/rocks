#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

#include <string.h>

// 시험하는 코드가 쓴 로그를 세는 도구다.
//
//   CapturedLogs logs;
//   LogInstallScope installed(logs.logs);
//   ... 시험할 코드 ...
//   CHECK(logs.Count(LogLevel::Error, "GPU Scene is full: ...") == 1);
namespace rocks::render::testing {

// 로그 템플릿을 남기는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        } else {
            // 버린 줄이 있으면 센 수를 믿을 수 없다. 조용히 틀린 수를 내지 않는다.
            platform::Fatal("The captured log is full; raise its records or its minimum level");
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    uint32 CountAll(LogLevel level) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level ? 1 : 0;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// capture를 붙여 시작한 Manual LogSystem이다. 시험이 LogInstallScope로 설치한다(설치하지 않으면
// 아무 로그도 세지 않는다).
struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        // 그래프 풀은 자원마다 Debug 한 줄을 남겨 기록을 채운다. 그 줄을 세는 시험은 없다.
        if (!logs.Start() || !logs.AddSink(capture) ||
            !logs.SetLevel("RenderGraph.Pool", LogLevel::Info)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    // 템플릿과 무관하게 이 수준으로 남긴 줄의 수다.
    uint32 CountAll(LogLevel level) noexcept {
        (void)logs.Pump();
        return capture.CountAll(level);
    }

    SystemAllocator allocator;
    TemplateCapture capture;
    LogSystem logs;
};

} // namespace rocks::render::testing
