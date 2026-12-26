#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>

// 컴포넌트가 재생하는 애니메이션 그래프의 기록을 세는 시험 도우미다(Docs/Design/AnimationGraph
// 15.12절).
namespace rocks::test::graph_component_fixture {

// 그래프 컴포넌트의 기록 수다.
class GraphLogs final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        unused += message.Contains("does not use the value given to parameter", Exact) ? 1 : 0;
        notPlayed += message.Contains("could not be played on skinned mesh", Exact) ? 1 : 0;
        noSlotNode += message.Contains("has no slot node for it", Exact) ? 1 : 0;
        noSlotLayer += message.Contains("has no slot layer for it", Exact) ? 1 : 0;
        notUpdated += message.Contains("was not updated this frame", Exact) ? 1 : 0;
        notEvaluated += message.Contains("could not be evaluated", Exact) ? 1 : 0;
        notLoaded += message.Contains("failed to load", Exact) ? 1 : 0;
        tooManyTransitions += message.Contains("transitions at once", Exact) ? 1 : 0;
        tooManyRequests += message.Contains("than its Max Transition Requests", Exact) ? 1 : 0;
        droppedRequests += message.Contains("transition requests wait for a graph", Exact) ? 1 : 0;
        syncMismatch += message.Contains("are not in the same order as those of", Exact) ? 1 : 0;
        entryBlocked += message.Contains("cannot leave the junction it starts at", Exact) ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 unused = 0;
    uint32 notPlayed = 0;
    uint32 noSlotNode = 0;
    uint32 noSlotLayer = 0;
    uint32 notUpdated = 0;
    uint32 notEvaluated = 0;
    uint32 notLoaded = 0;
    uint32 entryBlocked = 0;
    uint32 syncMismatch = 0;
    uint32 tooManyTransitions = 0;
    uint32 tooManyRequests = 0;
    uint32 droppedRequests = 0;
};

// 시험 동안의 기록을 GraphLogs로 보낸다. 앞 시험이 남긴 기록은 먼저 버린다. rig보다 먼저 만든다.
struct GraphLogCapture {
    GraphLogCapture() noexcept
        : drained(Drain(allocator)), system(allocator, Config()), scope(system) {
        ready = system.Start().IsOk() && system.AddSink(logs).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope installed(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    const GraphLogs& Pumped() noexcept {
        (void)system.Pump();
        return logs;
    }

    GraphLogs logs;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope scope;
    bool ready = false;
};

} // namespace rocks::test::graph_component_fixture
