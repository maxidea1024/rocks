#pragma once

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>

namespace rocks::test::motion_warping_fixture {

// 받은 Warning의 문장을 모은다.
class WarningTexts final : public RuntimeLogSink {
public:
    explicit WarningTexts(Allocator& allocator) noexcept
        : allocator_(&allocator), texts_(allocator) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        String text(*allocator_);
        if (auto assigned = text.TryAssign(StringView(event.message)); !assigned) {
            return assigned;
        }

        return texts_.TryPushBack(Move(text));
    }

    uint32 Count(StringView part) const noexcept {
        uint32 count = 0;
        for (const String& text : texts_) {
            count += text.View().Contains(part, StringComparison::CaseSensitive) ? 1 : 0;
        }

        return count;
    }

private:
    Allocator* allocator_;
    Array<String> texts_;
};

// 시험 동안의 Warning을 모은다. 앞 시험이 남긴 기록은 먼저 버린다.
struct WarpWarningLog {
    WarpWarningLog() noexcept
        : warnings(allocator), drained(Drain(allocator)), system(allocator, Config()),
          installed(system) {
        ready = drained && system.Start().IsOk() && system.AddSink(warnings).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        const bool started = reset.Start().IsOk();
        LogInstallScope scope(reset);
        return started;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    // part가 든 Warning의 수다.
    uint32 Count(StringView part) noexcept {
        (void)system.Pump();
        return warnings.Count(part);
    }

    SystemAllocator allocator;
    WarningTexts warnings;
    bool drained = false;
    LogSystem system;
    LogInstallScope installed;
    bool ready = false;
};

} // namespace rocks::test::motion_warping_fixture
