#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>

namespace rocks::ui::test {

// 시험 하나 동안 Warning 이상 로그를 범주별로 센다. 수명 경고(Docs/Design/UiToolkit 21.4절 —
// 명시 해제 없이 버려진 UserWidget Element, Shutdown 없이 부서진 Application)가 없음을 단언할 때
// 쓴다. 이 범위 동안 Log::* 가 여기로 가고, 끝나면 이전 대상으로 돌아간다. Manual 모드라 세는
// 함수가 쌓인 기록을 먼저 내보낸다.
//
// 사용 예:
//   test::WarningCapture warnings;
//   REQUIRE(warnings.started);
//   ...
//   CHECK(warnings.UiWarnings() == 0);
struct WarningCapture {
    // 설치하기 전에 시작한다: 설치가 알리는 기록(설치 전에 버린 기록 수)이 시작 전 시스템에서
    // 버려지지 않고 sink에 닿는다.
    WarningCapture() noexcept
        : logs(logAllocator, Config()), started(StartLogs(logs, sink)), installed(logs) {
    }

    static bool StartLogs(LogSystem& system, RuntimeLogSink& output) noexcept {
        return system.Start().IsOk() && system.AddSink(output).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    // UI 범주(UiWidget·UiFramework와 그 하위 범주, 예: UiWidget.ShadowBox)의 Warning 이상 기록
    // 수다.
    uint32 UiWarnings() noexcept {
        (void)logs.Pump();
        return sink.ui;
    }

    // 그 밖의 범주의 Warning 이상 기록 수다.
    uint32 OtherWarnings() noexcept {
        (void)logs.Pump();
        return sink.other;
    }

    // 이후 category(정확히)의 Warning 이상 기록 가운데 문구에 text가 든 것을 센다(문자열은 이
    // 수집기보다 오래 살아야 한다 — 보통 리터럴).
    void Watch(StringView category, StringView text) noexcept {
        (void)logs.Pump();
        sink.watchCategory = category;
        sink.watchText = text;
        sink.watched = 0;
    }

    // Watch 뒤 맞은 기록 수다.
    uint32 Watched() noexcept {
        (void)logs.Pump();
        return sink.watched;
    }

    // category가 root 자신이거나 "root." 아래 하위 범주인가.
    static bool IsUiCategory(StringView category, StringView root) noexcept {
        return category.StartsWith(root, StringComparison::CaseSensitive) &&
               (category.ByteCount() == root.ByteCount() ||
                category.Data()[root.ByteCount()] == '.');
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level < LogLevel::Warning) {
                return Result<void>::Success();
            }

            if (!watchText.IsEmpty() && event.category == watchCategory &&
                event.message.Contains(watchText, StringComparison::CaseSensitive)) {
                ++watched;
            }

            if (IsUiCategory(event.category, "UiWidget") ||
                IsUiCategory(event.category, "UiFramework")) {
                ++ui;
            } else {
                ++other;
            }

            return Result<void>::Success();
        }

        uint32 ui = 0;
        uint32 other = 0;
        StringView watchCategory;
        StringView watchText;
        uint32 watched = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    bool started = false;
    LogInstallScope installed;
};

} // namespace rocks::ui::test
