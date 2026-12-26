#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>

namespace rocks::texture_cache_test {

// 로그 범주 하나의 Error와 Warning 수를 센다. 다른 객체보다 먼저 만든다(그 객체들이 남기는 로그를
// 받는다):
//   LogErrorCapture logs("WorldIntegration.RenderTargets");
//   REQUIRE(logs.started);
//   ...
//   CHECK(logs.Errors() == 1);
class LogErrorCapture {
public:
    explicit LogErrorCapture(StringView category) noexcept
        : errors_(category), drained_(Drain(allocator_)), logs_(allocator_, Config()),
          installed_(logs_) {
        started = logs_.Start().IsOk() && logs_.AddSink(errors_).IsOk();
    }

    LogErrorCapture(const LogErrorCapture&) = delete;
    LogErrorCapture& operator=(const LogErrorCapture&) = delete;

    uint32 Errors() noexcept {
        (void)logs_.Pump();
        return errors_.count;
    }

    uint32 Warnings() noexcept {
        (void)logs_.Pump();
        return errors_.warnings;
    }

    bool started = false;

private:
    class CategoryErrors final : public RuntimeLogSink {
    public:
        explicit CategoryErrors(StringView category) noexcept : category_(category) {
        }

        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.category == category_) {
                count += event.level == LogLevel::Error ? 1u : 0u;
                warnings += event.level == LogLevel::Warning ? 1u : 0u;
            }

            return Result<void>::Success();
        }

        uint32 count = 0;
        uint32 warnings = 0;

    private:
        StringView category_;
    };

    // 앞 시험이 남긴 기록을 버린다.
    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope scope(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    CategoryErrors errors_;
    SystemAllocator allocator_;
    bool drained_ = false;
    LogSystem logs_;
    LogInstallScope installed_;
};

} // namespace rocks::texture_cache_test
