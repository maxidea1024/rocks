#pragma once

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

// 노드 실행 결과다(UE EBTNodeResult — 쓰는 곳은 AI2b 실행기).
enum class BtNodeResult : uint8 {
    Succeeded,
    Failed,
    Aborted,
    InProgress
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

// 보조 노드의 가지 번호 표지다(UE BTSpecialChild::OwnedByComposite — composite 자신의 service).
inline constexpr uint8 BtChildOwnedByComposite = 0xFF;

// composite의 다음 자식 특수 값이다(UE BTSpecialChild).
inline constexpr int32 BtChildNotInitialized = -1;
inline constexpr int32 BtChildReturnToParent = -2;

} // namespace rocks
