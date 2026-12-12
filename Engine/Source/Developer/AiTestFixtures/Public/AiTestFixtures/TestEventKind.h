#pragma once

#include <Base/Types.h>

namespace rocks::ai_fixture {

// 시험 노드가 TestEventLog에 남기는 사건 종류다(Docs/Design/AiRuntime 4.13절). Describe 기호는
// TestEventSymbol이다.
enum class TestEventKind : uint8 {
    // task ExecuteTask("!").
    Execute,
    // task AbortTask("x").
    Abort,
    // task TickTask("t", detail = delta ms).
    TickTask,
    // task OnTaskFinished("f", detail = BtNodeResult).
    TaskFinished,
    // task OnMessage("m", detail = 성공이면 1).
    Message,
    // 보조 노드 OnBecomeRelevant("+").
    BecomeRelevant,
    // 보조 노드 OnCeaseRelevant("-").
    CeaseRelevant,
    // 보조 노드 TickNode("~", detail = delta ms).
    TickNode,
    // service OnSearchStart("s").
    SearchStart,
    // decorator OnNodeActivation("a").
    Activation,
    // decorator OnNodeDeactivation("d", detail = BtNodeResult).
    Deactivation,
    // decorator OnNodeProcessed("p", detail = BtNodeResult).
    Processed,
    // decorator CalculateRawConditionValue("?", detail = 돌려준 값).
    Condition,
    // InitializeMemory("i", detail = BtMemoryInit).
    InitializeMemory,
    // CleanupMemory("c", detail = BtMemoryClear).
    CleanupMemory,
    // 종류 수다(사건이 아니다).
    Count
};

// Describe가 사건 종류마다 쓰는 기호다(TestEventKind 순서).
inline constexpr char TestEventSymbols[] = "!xtfm+-~sadp?ic";

static_assert(sizeof(TestEventSymbols) - 1 == static_cast<usize>(TestEventKind::Count));

// kind 한 종류의 mask bit다.
constexpr uint32 TestEventBit(TestEventKind kind) noexcept {
    return 1u << static_cast<uint32>(kind);
}

// 모든 사건 종류의 mask다.
inline constexpr uint32 TestEventAll = (1u << static_cast<uint32>(TestEventKind::Count)) - 1;

// task 사건(실행·중단·Tick·끝·메시지)의 mask다.
inline constexpr uint32 TestEventTask =
    TestEventBit(TestEventKind::Execute) | TestEventBit(TestEventKind::Abort) |
    TestEventBit(TestEventKind::TickTask) | TestEventBit(TestEventKind::TaskFinished) |
    TestEventBit(TestEventKind::Message);

// node memory 사건(초기화·정리)의 mask다.
inline constexpr uint32 TestEventMemory =
    TestEventBit(TestEventKind::InitializeMemory) | TestEventBit(TestEventKind::CleanupMemory);

} // namespace rocks::ai_fixture
