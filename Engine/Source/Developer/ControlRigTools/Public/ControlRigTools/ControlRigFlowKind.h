#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일러가 명령으로 바꾸는 노드의 종류다(Docs/Design/ControlRig 8.5절).
enum class ControlRigFlowKind : uint8 {
    Construction,
    Forward,
    Backward,
    Interaction,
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

} // namespace rocks
