#pragma once

#include <Base/Types.h>

namespace rocks {

// rig 프로그램의 명령이다(Docs/Design/ControlRig 3.5절). 번호는 저장하는 값이라 바꾸지 않는다.
// 괄호 안은 first, second, third의 뜻이다. 목적지는 명령의 번호다.
enum class RigOpcode : uint32 {
    // 이벤트를 끝낸다. 부른 이벤트가 있으면 돌아간다.
    End = 0,
    // 노드의 함수를 부른다(노드, 첫 피연산자). 피연산자는 노드의 값 핀 순서다.
    Call = 1,
    // 값이나 성분을 옮긴다(복사).
    Copy = 2,
    // (목적지)
    Jump = 3,
    // Bool이 거짓이면 간다(목적지, 피연산자).
    JumpIfFalse = 4,
    // Int나 Enum의 값이 표에 있으면 그곳으로 간다. 없으면 다음 명령이다(피연산자, 첫 항목, 항목
    // 수).
    JumpTable = 5,
    // 반복을 시작한다. 한 번도 돌지 않으면 LoopEnd의 다음으로 간다(반복, LoopEnd의 번호).
    LoopBegin = 6,
    // 다음 차례로 돌아가거나 반복을 끝낸다(LoopBegin의 번호).
    LoopEnd = 7,
    // 가장 안쪽 반복에서 나간다.
    LoopExit = 8,
    // 가장 안쪽 반복의 다음 차례로 간다.
    LoopContinue = 9,
    // 다른 이벤트를 돌고 돌아온다(이벤트).
    CallEvent = 10
};

inline constexpr uint32 RigOpcodeCount = 11;

struct RigInstruction {
    RigOpcode opcode = RigOpcode::End;
    uint32 first = 0;
    uint32 second = 0;
    uint32 third = 0;

    friend constexpr bool operator==(const RigInstruction&,
                                     const RigInstruction&) noexcept = default;
};

} // namespace rocks
