#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>

// 슬롯 레이어의 Warning을 세는 시험 도우미다(Docs/Design/AnimationComposition 7.2, 11.2절).
namespace rocks::test::composition_component_fixture {

// 경고 수다. 슬롯과 본의 경고를 나눠 센다.
class Warnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        if (event.level == LogLevel::Warning) {
            noLayer += message.Contains("has no slot layer for it", Exact) ? 1 : 0;
            noBone += message.Contains("the branch is ignored", Exact) ? 1 : 0;
            noBase += message.Contains("its base pose is not available", Exact) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    uint32 noLayer = 0;
    uint32 noBone = 0;
    uint32 noBase = 0;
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
