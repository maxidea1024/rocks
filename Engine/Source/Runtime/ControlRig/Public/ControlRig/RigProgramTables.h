#pragma once

#include <Base/Types.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigInstruction.h>
#include <ControlRig/RigOperand.h>
#include <ControlRig/RigValueComponent.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 상수 하나다. 값은 numbers에 타입마다 정해진 개수의 수로 적는다(ReadRigValue). 배열이 아니면
// count는 1이다.
struct RigProgramConstant {
    RigValueType type = RigValueType::Float;
    bool isArray = false;
    uint32 count = 1;
    uint32 firstNumber = 0;
};

// 작업 값 하나다. 노드의 출력마다 하나 있다.
struct RigProgramWork {
    RigValueType type = RigValueType::Float;
    bool isArray = false;
};

// rig의 변수다. initial은 같은 타입의 상수다.
struct RigProgramVariable {
    Name name;
    RigValueType type = RigValueType::Float;
    bool isArray = false;
    // 게임과 애니메이션 그래프가 값을 넣을 수 있는지다.
    bool isPublic = false;
    uint32 initial = 0;
};

// 노드 하나다. 이벤트 하나의 Call 하나만 이것을 가리킨다.
struct RigProgramNode {
    StringView key;
    uint32 version = 1;
    // 속성 Record다. 비어 있으면 모두 기본값이다.
    Span<const uint8> properties;
    // Any 핀의 타입이다. Any 핀이 없으면 쓰지 않는다.
    RigValueType anyType = RigValueType::Float;
};

struct RigProgramCopy {
    RigOperand source;
    RigOperand target;
    RigValueComponent sourceComponent = RigValueComponent::Whole;
    RigValueComponent targetComponent = RigValueComponent::Whole;
};

// JumpTable의 항목이다. 한 명령의 항목은 value가 커지는 순서다.
struct RigProgramJump {
    int32 value = 0;
    uint32 target = 0;
};

// 반복 하나다. source가 Int이면 그 수만큼 돌고, 배열이면 원소마다 돈다.
struct RigProgramLoop {
    RigOperand source;
    // Int, 0부터 센 차례다. 없어도 된다.
    RigOperand index;
    // Float, 처음이 0이고 마지막이 1이다. 하나만 돌면 0이다. 없어도 된다.
    RigOperand ratio;
    // 배열의 원소를 복사해 둘 곳이다. source가 배열일 때만 있을 수 있다.
    RigOperand element;
};

// 이벤트 하나다. 시작 명령이 커지는 순서로 있고, 다음 이벤트의 시작 앞까지가 이 이벤트의 명령이다.
struct RigProgramEvent {
    RigEvent event = RigEvent::Forward;
    // Named에만 있다.
    Name name;
    uint32 firstInstruction = 0;
};

// 컴파일러가 만들거나 파일에서 읽은 그대로의 프로그램이다(Docs/Design/ControlRig 7.3절). 믿지
// 않는다. RigProgram::Link가 검사한다. 배열을 갖지 않고 가리킨다.
struct RigProgramTables {
    Span<const RigInstruction> instructions;
    // Call의 피연산자다.
    Span<const RigOperand> operands;
    Span<const RigProgramConstant> constants;
    Span<const double> numbers;
    Span<const Name> names;
    Span<const RigProgramWork> works;
    Span<const RigProgramVariable> variables;
    Span<const RigProgramNode> nodes;
    Span<const RigProgramCopy> copies;
    Span<const RigProgramJump> jumps;
    Span<const RigProgramLoop> loops;
    Span<const RigProgramEvent> events;
};

} // namespace rocks
