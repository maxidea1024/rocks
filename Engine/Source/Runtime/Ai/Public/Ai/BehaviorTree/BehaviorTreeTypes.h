#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// behavior tree 공용 형식·상한이다(UE BehaviorTreeTypes.h — Docs/Design/AiRuntime 3장).

// decorator가 조건이 바뀔 때 중단하는 범위다(UE EBTFlowAbortMode — 3.4절). 부모 composite가 못
// 하는 값은 template 만들기가 고친다(3.7절 4).
ROCKS_ENUM()
enum class BtFlowAbortMode : uint8 {
    None,
    LowerPriority,
    Self,
    Both
};

// 가지 decorator 논리 연산 종류다(UE EBTDecoratorLogic). Test는 number번 decorator 결과, And·Or·
// Not은 뒤따르는 number개 연산의 결합이다.
ROCKS_ENUM()
enum class BtDecoratorLogicOp : uint8 {
    Invalid,
    Test,
    And,
    Or,
    Not
};

// BtSimpleParallel이 main task가 끝났을 때 배경 트리를 다루는 방식이다(UE EBTParallelMode —
// Docs/Design/AiRuntime 5.6절).
ROCKS_ENUM()
enum class BtParallelMode : uint8 {
    // main task가 끝나면 배경 트리를 바로 중단한다.
    AbortBackground,
    // 배경 트리가 끝나기를 기다린다.
    WaitForBackground
};

// decorator 중단 요청 방식이다(UE EBTDecoratorAbortRequest — 5.3절).
enum class BtDecoratorAbortRequest : uint8 {
    // 조건 결과가 바뀔 때만 요청한다.
    ConditionResultChanged,
    // 조건이 통과하면 그 가지가 실행 중이어도 요청한다(가지를 처음부터 다시).
    ConditionPassing
};

// 두 노드의 상대 우선순위다(UE EBTNodeRelativePriority — 5.3절).
enum class BtNodeRelativePriority : uint8 {
    Lower,
    Same,
    Higher
};

// 노드 실행 결과다(UE EBTNodeResult — 쓰는 곳은 AI2b 실행기). 표준 노드 속성(LoopUntil·
// FinishWithResult — 8장)이 값 또는 key로 받는다.
ROCKS_ENUM(ScriptType)
enum class BtNodeResult : uint8 {
    Succeeded,
    Failed,
    Aborted,
    InProgress
};

// blackboard decorator가 key가 바뀔 때 중단을 요청하는 방식이다(UE EBTBlackboardRestart —
// Docs/Design/AiRuntime 8.4절).
ROCKS_ENUM()
enum class BtBlackboardRestart : uint8 {
    // 값이 바뀌면 조건이 통과할 때 가지를 다시 시작한다.
    ValueChange,
    // 조건 결과가 바뀔 때만 요청한다.
    ResultChange
};

// 두 blackboard key 값 비교 시험이다(UE EBlackBoardEntryComparison — 8.4절).
ROCKS_ENUM()
enum class BtBlackboardEntryComparison : uint8 {
    Equal,
    NotEqual
};

// 경로가 있는지 묻는 방식이다(UE EPathExistanceQueryType — 8.13절).
ROCKS_ENUM()
enum class BtPathExistenceQueryType : uint8 {
    // navmesh 위 2D raycast다(매우 빠름).
    NavmeshRaycast2D,
    // 계층 질의다(빠름 — Rocks는 부분 경로 금지 경로 찾기, 8.14절).
    HierarchicalQuery,
    // 경로 찾기다(느림).
    RegularPathFinding
};

// node memory를 만드는 까닭이다(UE EBTMemoryInit).
enum class BtMemoryInit : uint8 {
    // 실행 instance를 처음 만든다.
    Initialize,
    // 보관했던 하위 트리 instance를 되살린다(AI2d).
    RestoreSubtree
};

// node memory를 정리하는 까닭이다(UE EBTMemoryClear).
enum class BtMemoryClear : uint8 {
    // 실행 instance를 없앤다.
    Destroy,
    // 하위 트리 instance를 보관한다(AI2d).
    StoreSubtree
};

// 노드 실행 순번이다(UE uint16 ExecutionIndex). template 안 노드 배열 번호와 같다.
using BtExecutionIndex = uint16;

// 없는 실행 순번이다(뿌리의 부모 등 — UE MAX_uint16).
inline constexpr BtExecutionIndex InvalidBtExecutionIndex = 0xFFFF;

// template 하나의 노드 수 상한이다(순번 0 … 0xFFFE).
inline constexpr uint32 MaxBehaviorTreeNodes = 0xFFFF;

// 트리 깊이 상한이다(UE uint8 TreeDepth — 뿌리 0).
inline constexpr uint32 MaxBehaviorTreeDepth = 0xFF;

// composite 하나의 자식 수 상한이다(UE 보조 노드 가지 번호 uint8 — 0xFF는 OwnedByComposite).
inline constexpr uint32 MaxBehaviorTreeChildren = 0xFF;

// 한 묶음(요청 트리 + 정적 하위 트리)의 template 수 상한이다(3.7절 1).
inline constexpr uint32 MaxBehaviorTreeTemplates = 256;

// 묶음 안 template 번호다(0 = 요청 트리).
using BtTemplateIndex = uint16;

// 없는 template 번호다(하위 트리 참조가 비었을 때).
inline constexpr BtTemplateIndex InvalidBtTemplateIndex = 0xFFFF;

// 가지 하나의 decorator 논리 연산 수 상한이다(실행기 연산 stack이 고정 크기 — 3.7절 3, 4.5절).
inline constexpr uint32 MaxBtDecoratorOps = 0xFF;

// 트리 실행 방식이다(UE EBTExecutionMode — 4.4절).
enum class BtExecutionMode : uint8 {
    // 끝나면 멈춘다.
    SingleRun,
    // 끝나면 뿌리부터 다시 한다.
    Looped
};

// 정지 방식이다(UE EBTStopMode).
enum class BtStopMode : uint8 {
    // latent 중단을 기다린다.
    Safe,
    // 기다리지 않는다.
    Forced
};

// 다시 시작 방식이다(UE EBTRestartMode).
enum class BtRestartMode : uint8 {
    // 뿌리에서 다시 탐색한다(활성 노드 알림은 다시 하지 않는다).
    ForceReevaluateRootNode,
    // 정지 뒤 처음부터 시작한다.
    CompleteRestart
};

// instance의 활성 노드 종류다(UE EBTActiveNode).
enum class BtActiveNode : uint8 {
    Composite,
    ActiveTask,
    AbortingTask,
    InactiveTask
};

// task 상태다(UE EBTTaskStatus).
enum class BtTaskStatus : uint8 {
    Active,
    Aborting,
    Inactive
};

// 탐색 대기열 항목 종류다(UE EBTNodeUpdateMode).
enum class BtNodeUpdateMode : uint8 {
    Unknown,
    Add,
    Remove
};

// 미룰 수 있는 branch action이다(UE EBTBranchAction — 비트, 4.9절).
enum class BtBranchAction : uint16 {
    None = 0,
    DecoratorEvaluate = 1 << 0,
    DecoratorActivateIfNotExecuting = 1 << 1,
    DecoratorActivateEvenIfExecuting = 1 << 2,
    DecoratorDeactivate = 1 << 3,
    UnregisterAuxNodes = 1 << 4,
    StopTreeSafe = 1 << 5,
    StopTreeForced = 1 << 6,
    ActiveNodeEvaluate = 1 << 7,
    SubTreeEvaluate = 1 << 8,
    ProcessPendingInitialize = 1 << 9,
    Cleanup = 1 << 10,
    UninitializeComponent = 1 << 11,
    DecoratorActivate = DecoratorActivateIfNotExecuting | DecoratorActivateEvenIfExecuting,
    StopTree = StopTreeSafe | StopTreeForced,
    // 트리 모양을 바꾸는 action이다(UE Changing_Topology_Actions).
    ChangingTopologyActions =
        UnregisterAuxNodes | StopTree | ProcessPendingInitialize | Cleanup | UninitializeComponent,
    All = DecoratorEvaluate | DecoratorActivate | DecoratorDeactivate | UnregisterAuxNodes |
          StopTree | ActiveNodeEvaluate | SubTreeEvaluate | ProcessPendingInitialize | Cleanup |
          UninitializeComponent
};

constexpr BtBranchAction operator|(BtBranchAction left, BtBranchAction right) noexcept {
    return static_cast<BtBranchAction>(static_cast<uint16>(left) | static_cast<uint16>(right));
}

constexpr BtBranchAction operator&(BtBranchAction left, BtBranchAction right) noexcept {
    return static_cast<BtBranchAction>(static_cast<uint16>(left) & static_cast<uint16>(right));
}

constexpr BtBranchAction operator~(BtBranchAction value) noexcept {
    return static_cast<BtBranchAction>(~static_cast<uint16>(value) &
                                       static_cast<uint16>(BtBranchAction::All));
}

// Tick을 끄는 다음 Tick 시간이다(UE UE::BehaviorTree::DisableTick = FLT_MAX).
inline constexpr float BtDisableTick = NumericLimits<float>::Max();

// 처음 Tick 전 0 간격 대신 쓰는 아주 작은 간격이다(UE FORCE_TICK_INTERVAL_DT = KINDA_SMALL_NUMBER).
inline constexpr float BtForceTickInterval = 1.0e-4f;

// 보조 노드의 가지 번호 표지다(UE BTSpecialChild::OwnedByComposite — composite 자신의 service).
inline constexpr uint8 BtChildOwnedByComposite = 0xFF;

// composite의 다음 자식 특수 값이다(UE BTSpecialChild).
inline constexpr int32 BtChildNotInitialized = -1;
inline constexpr int32 BtChildReturnToParent = -2;

} // namespace rocks
