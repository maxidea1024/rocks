#pragma once

#include <Base/Types.h>

namespace rocks {

// rig 문서의 진단과 연결을 거절한 까닭의 번호다(Docs/Design/ControlRig 8장). 번호는 바꾸지 않고
// 끝에만 더한다. 1000 아래는 NodeGraph의 것이다.
enum class ControlRigDiagnosticCode : uint32 {
    None = 0,
    WrongDomain = 1000,
    CollapsedInvalid,
    UnknownNodeType,
    NodeVersionMismatch,
    InvalidProperties,
    InvalidPinValue,
    RetainedPinConnected,
    Cycle,
    // 실행 핀과 값 핀을 이었다.
    ExecutionMismatch,
    // 실행 출력 하나가 여러 곳으로 간다.
    ExecutionForked,
    TypeMismatch,
    UnknownEnum,
    // Any 핀의 타입을 정할 것이 없다.
    AnyTypeUnknown,
    AnyTypeConflict,
    EmptyEventName,
    DuplicateEvent,
    UnknownEvent,
    EventCycle,
    InvalidVariable,
    DuplicateVariable,
    UnknownVariable,
    VariableTypeMismatch,
    OutsideLoop,
    // 실행 노드의 출력을 그 노드보다 앞이나 다른 이벤트에서 읽는다.
    ValueNotReady,
    // 경고: 출력을 낸 노드가 돌지 않았을 수 있다.
    ValueMaybeMissing,
    // 경고: 실행 줄에 이어지지 않은 실행 노드다.
    NodeNotExecuted,
    // 경고: 계층에 없는 요소의 이름이다.
    UnknownElement,
    LoopTooDeep,
    ProgramTooLarge,
    InvalidHierarchy,
    InternalError,
    // 함수의 그래프에 노드가 빠졌거나 남는다.
    FunctionInvalid,
    FunctionMissing,
    FunctionNotPublic,
    // 함수가 자기를 다시 부른다.
    FunctionCycle,
    FunctionTooLarge,
    // 다른 rig의 함수가 쓰는 변수를 잇지 않았다.
    FunctionVariableUnmapped,
    // 경고: 함수가 핀의 타입을 바꿔 적은 값을 버렸다.
    FunctionPinChanged,
    // 요소, 커넥터, 변수, 이벤트의 이름에 '/'가 있다. 모듈의 이름을 앞에 붙이는 글자다.
    InvalidName,
    // 조립 rig의 그래프가 이벤트에서 무엇을 한다.
    ModularRigHasEvents,
    // 모듈 목록에 적은 것이 틀렸다(ControlRigModuleProblem). 그 항목만 쓰지 않는 것은 경고다.
    InvalidModule
};

} // namespace rocks
