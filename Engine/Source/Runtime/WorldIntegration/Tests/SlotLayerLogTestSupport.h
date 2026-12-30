#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>

// 컴포지션 컴포넌트의 Warning을 세는 시험 도우미다(Docs/Design/AnimationComposition 6.11, 7.2,
// 11.2절).
namespace rocks::test::composition_component_fixture {

// 경고 수다. 종류마다 나눠 센다.
class Warnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        if (event.level == LogLevel::Warning) {
            noLayer += message.Contains("has no slot layer for it", Exact) ? 1 : 0;
            noBone += message.Contains("the branch is ignored", Exact) ? 1 : 0;
            noBase += message.Contains("its base pose is not available", Exact) ? 1 : 0;
            notSent += message.Contains("is not sent to scripts", Exact) ? 1 : 0;
            notReturned += message.Contains("is not returned to the script", Exact) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    uint32 noLayer = 0;
    uint32 noBone = 0;
    uint32 noBase = 0;
    // 문자열을 만들지 못해 스크립트에 넘기지 않은 이벤트와 상태다(6.11절).
    uint32 notSent = 0;
    uint32 notReturned = 0;
};

// 시험 동안의 기록을 Warnings로 보낸다. 앞 시험이 남긴 기록은 먼저 버린다.
struct Logs {
    Logs() noexcept : drained(Drain(allocator)), system(allocator, Config()), installed(system) {
        ready = system.Start().IsOk() && system.AddSink(warnings).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope scope(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    const Warnings& Pumped() noexcept {
        (void)system.Pump();
        return warnings;
    }

    Warnings warnings;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope installed;
    bool ready = false;
};

// 가지 하나다. bone이 비어 있으면 온몸이다.

} // namespace rocks::test::composition_component_fixture
