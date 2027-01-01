#pragma once

#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Platform/Fatal.h>

// PlumeCompiler 시험의 로그 기록을 레벨·템플릿으로 센다(실패 경로가 원인을 남기는지 본다 — 조용한
// 실패 금지). PlumeCompilerTestLogs가 Manual LogSystem에 붙인다.
//
// 사용 예:
//   PlumeCompilerTestLogs logs;
//   LogInstallScope installed(logs.logs);
//   ...
//   CHECK(logs.Count(LogLevel::Error, "Template {Value}") == 1);
//   CHECK(logs.CountContaining(LogLevel::Warning, "has no static switch recipe") == 1);
//   CHECK(logs.CountWith(LogLevel::Error, "Template {Value}", "Value=3;") == 1);
namespace rocks::plume_compiler_test {

// buffer의 used 자리부터 text를 이어 쓰고(끝 0 유지 — 넘으면 자름) 새 길이를 돌려준다.
inline usize CaptureCopy(char* buffer, usize capacity, usize used, StringView text) noexcept {
    const usize bytes = math::Min(text.ByteCount(), capacity - 1 - used);
    for (usize index = 0; index < bytes; ++index) {
        buffer[used + index] = text.Data()[index];
    }

    buffer[used + bytes] = 0;
    return used + bytes;
}

class PlumeCompilerLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    // 템플릿을 담는 크기다(끝 0 포함). 이보다 긴 템플릿으로 세면 잘린 기록과 견주게 되어 늘 0이므로
    // Count·CountWith가 Fatal로 멈춘다(조용한 불일치 금지).
    static constexpr usize TextBytes = 256;
    // 속성 기록("이름=값;"을 이은 글)의 크기다. 넘으면 잘린다.
    static constexpr usize PropertyBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            CaptureCopy(templates[count], TextBytes, 0, event.messageTemplate);
            usize used = 0;
            for (const LogProperty& property : event.properties) {
                used = CaptureCopy(properties[count], PropertyBytes, used, property.name);
                used = CaptureCopy(properties[count], PropertyBytes, used, "=");
                used = CaptureCopy(properties[count], PropertyBytes, used, property.text);
                used = CaptureCopy(properties[count], PropertyBytes, used, ";");
            }

            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, StringView text) const noexcept {
        NeedFits(text);
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && StringView(templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    // 템플릿에 part가 든(대소문자 구분) 기록 수다. TextBytes보다 긴 템플릿은 앞 TextBytes − 1
    // byte만 남으므로 part는 그 안에 있어야 한다. 빈 part는 계약 위반(Fatal)이다.
    uint32 CountContaining(LogLevel level, StringView part) const noexcept {
        NeedFits(part);
        if (part.IsEmpty()) {
            platform::Fatal("PlumeCompilerLogCapture part is empty");
        }

        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level &&
                StringView(templates[index]).Contains(part, StringComparison::CaseSensitive)) {
                ++matches;
            }
        }

        return matches;
    }

    // 템플릿과 속성 글("Section=Stats;Cause=...;" — 템플릿 속성 순서)이 모두 같은 기록 수다.
    uint32 CountWith(LogLevel level, StringView text, StringView propertyText) const noexcept {
        NeedFits(text);
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && StringView(templates[index]) == text &&
                StringView(properties[index]) == propertyText) {
                ++matches;
            }
        }

        return matches;
    }

    // 찾을 템플릿이 TextBytes 안에 드는가(들지 않으면 Fatal — 크기를 늘려야 한다).
    static void NeedFits(StringView text) noexcept {
        if (text.ByteCount() >= TextBytes) {
            platform::Fatal("PlumeCompilerLogCapture template is longer than TextBytes");
        }
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    char properties[MaxRecords][PropertyBytes]{};
    uint32 count = 0;
};

} // namespace rocks::plume_compiler_test
