#pragma once

#include <Base/Types.h>

namespace rocks {

// 애니메이션 그래프의 컴파일 진단 코드다(Docs/Design/AnimationGraph 13.11절). 공통 불변식의 번호와
// 겹치지 않게 1000부터 쓴다. 편집기와 자동화가 번호로 알아보므로 끝에만 더한다.
enum class AnimationGraphDiagnosticCode : uint32 {
    None = 0,
    // 문서가 애니메이션 그래프가 아니다.
    WrongDomain = 1000,
    // 접힌 그래프를 펼 수 없다.
    CollapsedInvalid,
    UnknownNodeType,
    NodeVersionMismatch,
    // 이 자리에 둘 수 없는 노드다.
    NodeNotAllowed,
    MissingOutput,
    DuplicateOutput,
    MissingPoseInput,
    // 자세 하나를 두 곳에서 쓴다.
    PoseOutputShared,
    Cycle,
    // 저장한 자세를 거친 순환이다.
    SavedPoseCycle,
    InvalidProperties,
    InvalidPinValue,
    TypeMismatch,
    // 없어진 핀에 간선이 남아 있다.
    RetainedPinConnected,
    UnknownParameter,
    ParameterTypeMismatch,
    InvalidParameter,
    DuplicateParameter,
    TooManyParameters,
    // 에셋을 고르지 않았거나 참조 배열에 없다.
    UnresolvedAsset,
    EmptySavedPoseName,
    DuplicateSavedPose,
    UnknownSavedPose,
    AdditiveMismatch,
    // 경고: 축이 하나인 블렌드에 Y를 이었다.
    BlendAxisUnused,
    ProgramTooLarge,
    // 만든 프로그램을 다시 읽지 못했다. 컴파일러의 결함이다.
    InternalError,
    // 클립이나 블렌드의 스켈레톤이 그래프와 다르다.
    SkeletonMismatch,
    // 슬롯 노드에 슬롯을 고르지 않았다.
    EmptySlotName,
    // 경고: 같은 슬롯을 쓰는 노드가 또 있다.
    DuplicateSlot,
    // 핀을 이을 때만 쓴다: 상태를 자기 자신에게 이었다.
    StateToItself,
    // 핀을 이을 때만 쓴다: 전이나 입구를 다른 전이에 이었다.
    TransitionToTransition,
    // 상태 기계, 상태, 전이, 분기점의 하위 그래프가 없다.
    MissingSubgraph,
    // 상태 기계나 상태의 이름이 없다.
    EmptyName,
    DuplicateName,
    // 상태 기계에 상태가 없다.
    MissingState,
    // 입구가 상태 하나에 이어지지 않았다.
    EntryNotConnected,
    // 전이의 양 끝이 상태 하나씩에 이어지지 않았다.
    TransitionNotConnected,
    // 상태 하나를 가리키지 않는 별칭으로 전이가 간다.
    AliasNotSingle,
    // 분기점에는 재생이 없어 자동 전이가 볼 끝이 없다.
    AutomaticFromJunction,
    // 다른 상태에 저장한 자세를 읽는다.
    SavedPoseOutOfReach,
    UnknownStateMachine,
    UnknownState,
    // 아래는 경고다. 입구에서 닿을 수 없는 상태다.
    UnreachableState,
    // 늘 참인 전이 뒤에 있어 고를 수 없다.
    BlockedTransition,
    // 조건에 아무것도 잇지 않아 늘 거짓이다.
    ConditionNotConnected,
    // 재생이 없는 상태에서 나가는 자동 전이다.
    AutomaticWithoutPlayer,
    // 별칭이 비었거나, 없는 상태를 가리킨다.
    AliasIncomplete,
    // 입구가 분기점인데 조건 없이 닿는 상태가 없다.
    EntryMayBlock,
    // 전이나 값 노드가 읽는 동기 그룹에 들어가는 재생이 없다.
    UnknownSyncGroup,
    // 아래는 다시 오류다. 불린 그래프에 있는 입력 pose가 부르는 노드에 없다.
    CallMissingInput,
    // 부르는 노드의 입력 pose나 파라미터가 불린 그래프에 없다.
    CallUnknownPin,
    CallTypeMismatch,
    CallSkeletonMismatch,
    // 그래프가 자기를 다시 부른다. 다른 그래프를 거치는 것도 같다.
    RecursiveGraph,
    // 그래프 안에서 그래프를 부르는 깊이가 상한을 넘는다.
    CallTooDeep,
    // 부르는 그래프를 모두 편 수가 상한을 넘는다.
    TooManyCalls,
    // 입력 pose의 이름이 다른 입력 pose나 파라미터와 겹친다.
    DuplicateInputPose,
    // 부르는 노드의 이름이 겹친다.
    DuplicateCall,
    // 경로에 쓸 수 없는 이름이다.
    InvalidPathName
};

} // namespace rocks
