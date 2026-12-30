#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일러가 명령으로 바꾸는 노드의 종류다(Docs/Design/ControlRig 8.5절).
enum class ControlRigFlowKind : uint8 {
    Construction,
    Forward,
    Backward,
    Interaction,
    PostConstruction,
    PreForward,
    PostForward,
    Connect,
    NamedEvent,
    CallEvent,
    Sequence,
    Branch,
    Switch,
    ForLoop,
    ForEach,
    Break,
    Continue,
    If,
    Select,
    GetVariable,
    SetVariable,
    Constant,
    CallFunction,
    FunctionInput,
    FunctionOutput
};

// 실행 줄의 시작인지다.
constexpr bool IsControlRigEvent(ControlRigFlowKind kind) noexcept {
    return kind <= ControlRigFlowKind::NamedEvent;
}

// 함수 그래프와 함께 생기는 노드인지다. 혼자 지우거나 복사할 수 없다.
constexpr bool IsBuiltWithControlRigFunction(ControlRigFlowKind kind) noexcept {
    return kind == ControlRigFlowKind::FunctionInput || kind == ControlRigFlowKind::FunctionOutput;
}

} // namespace rocks
