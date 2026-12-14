#pragma once

#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>

// PlumeCompiler 시험의 로그 기록을 레벨·템플릿으로 센다(실패 경로가 원인을 남기는지 본다 — 조용한
// 실패 금지). PlumeCompilerTestLogs가 Manual LogSystem에 붙인다.
//
// 사용 예:
//   PlumeCompilerTestLogs logs;
//   LogInstallScope installed(logs.logs);
//   ...
//   CHECK(logs.Count(LogLevel::Error, "Template {Value}") == 1);
namespace rocks::plume_compiler_test {

class PlumeCompilerLogCapture final : public RuntimeLogSink {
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

} // namespace rocks::plume_compiler_test
