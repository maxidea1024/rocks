#pragma once

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/Fatal.h>

// 기능 시스템이 남긴 로그를 모으는 시험 도구다(Docs/Design/ModularGameplay 6.9절).
namespace rocks::game_feature_test {

// GameFeatures 분류와 other 분류의 로그를 `Warning: 글` 줄로 모은다.
class GameFeatureLogText final : public RuntimeLogSink {
public:
    explicit GameFeatureLogText(Allocator& allocator, StringView other = "") noexcept
        : other_(other), text_(allocator) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "GameFeatures" && (other_.IsEmpty() || event.category != other_)) {
            return Result<void>::Success();
        }

        const StringView level = event.level == LogLevel::Error     ? StringView("Error: ")
                                 : event.level == LogLevel::Warning ? StringView("Warning: ")
                                                                    : StringView("Info: ");
        for (const StringView part : {level, event.message, StringView("\n")}) {
            if (auto written = text_.TryAppend(part); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    StringView Text() const noexcept {
        return text_.View();
    }

    void Clear() noexcept {
        text_.Clear();
    }

    // word가 나온 횟수다.
    uint32 Count(StringView word) const noexcept {
        uint32 count = 0;
        StringView rest = text_.View();
        StringView before;
        StringView after;
        while (rest.Split(word, before, after, StringComparison::CaseSensitive)) {
            ++count;
            rest = after;
        }

        return count;
    }

private:
    StringView other_;
    String text_;
};

// 로그를 손으로 내보내는 LogSystem이다. 만든 동안 설치된다. Pump 뒤에 text를 본다. 엔진보다 먼저
// 만든다. other는 함께 모을 분류이고 문자열 상수다.
struct GameFeatureLogs {
    explicit GameFeatureLogs(StringView other = "") noexcept
        : text(allocator, other), system(allocator, MakeConfig()), started(Begin()),
          installed(system) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Info;
        return config;
    }

    bool Begin() noexcept {
        if (!system.Start() || !system.AddSink(text)) {
            platform::Fatal("The game feature test log did not start");
        }

        return true;
    }

    void Pump() noexcept {
        (void)system.Pump();
    }

    // 지금까지 Warning과 Error가 없는지다. 상태가 바뀔 때마다 남는 Info는 보지 않는다.
    bool IsQuiet() noexcept {
        Pump();
        return text.Count("Warning: ") == 0 && text.Count("Error: ") == 0;
    }

    SystemAllocator allocator;
    GameFeatureLogText text;
    LogSystem system;
    // 설치하면 앞에서 버린 기록 수를 바로 알리므로 먼저 시작한다.
    bool started;
    LogInstallScope installed;
};

} // namespace rocks::game_feature_test
