#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>

#include <PlumeTestFixtures/PlumeCompilerLogCapture.h>

// 시험 동안 Manual LogSystem에 PlumeCompilerLogCapture를 붙인다(앞 시험이 남긴 알림은 버리는
// 설치로 비운다). 사용 예는 PlumeCompilerLogCapture.h.
namespace rocks::plume_compiler_test {

struct PlumeCompilerTestLogs {
    PlumeCompilerTestLogs() noexcept : logs(allocator, MakeConfig()) {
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

    uint32 CountContaining(LogLevel level, StringView part) noexcept {
        (void)logs.Pump();
        return capture.CountContaining(level, part);
    }

    uint32 CountWith(LogLevel level, StringView text, StringView properties) noexcept {
        (void)logs.Pump();
        return capture.CountWith(level, text, properties);
    }

    SystemAllocator allocator;
    PlumeCompilerLogCapture capture;
    LogSystem logs;
};

} // namespace rocks::plume_compiler_test
