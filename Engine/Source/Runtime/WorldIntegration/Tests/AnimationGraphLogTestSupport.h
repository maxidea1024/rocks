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
        syncMismatchInCall += message.Contains(" of Upper", Exact) ? 1 : 0;
        inputPoses += message.Contains("has input poses that only", Exact) ? 1 : 0;
        layerRejected += message.Contains("does not play graph", Exact) ? 1 : 0;
        foreignLayer += message.Contains("made for another skeleton", Exact) ? 1 : 0;
        badPostInputs += message.Contains("instead of one", Exact) ? 1 : 0;
        slotInPost += message.Contains("play before the post process", Exact) ? 1 : 0;
        inertiaInPost += message.Contains("has no Inertialization node", Exact) ? 1 : 0;
        noPost += message.Contains("has no post process animation graph", Exact) ? 1 : 0;
        missingName += message.Contains("or its skeleton does not have", Exact) ? 1 : 0;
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
    // 부르는 노드 Upper 안의 재생을 가리키는 것이다.
    uint32 syncMismatchInCall = 0;
    uint32 inputPoses = 0;
    uint32 missingName = 0;
    uint32 layerRejected = 0;
    // layerRejected 가운데 까닭이 스켈레톤인 것이다.
    uint32 foreignLayer = 0;
    // 후처리 그래프의 입력 pose가 하나가 아니다.
    uint32 badPostInputs = 0;
    uint32 slotInPost = 0;
    uint32 inertiaInPost = 0;
    // 후처리 그래프가 없는데 값을 받았다.
    uint32 noPost = 0;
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
