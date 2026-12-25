#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationPoseSpace.h>
#include <AnimationGraph/AnimationProgramIndex.h>
#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

// 저장하는 프로그램의 표다(Docs/Design/AnimationGraph 13.9절). 컴파일러가 채우고
// WriteAnimationProgram이 바이트로 적는다. 실행기는 이것이 아니라 로드가 만든
// AnimationGraphProgram을 읽는다.
namespace rocks {

// 표 안의 이어진 원소들이다.
struct AnimationProgramRange {
    uint32 first = 0;
    uint32 count = 0;

    friend constexpr bool operator==(AnimationProgramRange,
                                     AnimationProgramRange) noexcept = default;
};

struct AnimationProgramNodeType {
    // 등록표나 프로그램 바이트의 글자를 가리킨다.
    StringView key;
    uint32 version = 1;
};

struct AnimationProgramParameter {
    Name name;
    AnimationValueType type = AnimationValueType::Float;
    AnimationGraphValue defaultValue;
};

struct AnimationProgramConstant {
    AnimationValueType type = AnimationValueType::Float;
    AnimationGraphValue value;
};

struct AnimationProgramCommand {
    // nodeTypes의 번호다.
    uint32 nodeType = 0;
    // valueInputs의 범위다.
    AnimationProgramRange inputs;
    // properties의 범위다.
    AnimationProgramRange properties;
};

struct AnimationProgramPose {
    uint32 nodeType = 0;
    // poseInputs의 범위다. 저장한 자세를 읽는 노드는 저장 노드 하나를 적는다.
    AnimationProgramRange poses;
    AnimationProgramRange inputs;
    // requiredCommands의 범위다.
    AnimationProgramRange required;
    AnimationProgramRange properties;
    AnimationPoseSpace space = AnimationPoseSpace::Pose;
    // 이 노드가 든 전이 그래프의 전이다(transitions의 번호).
    uint32 transition = NoAnimationTransition;
};

// 전이나 분기점의 조건이다.
struct AnimationProgramCondition {
    // Bool이다.
    AnimationValueRef value;
    // requiredCommands의 범위다.
    AnimationProgramRange required;
};

struct AnimationProgramState {
    // 종류가 State나 StateJunction이다.
    uint32 nodeType = 0;
    AnimationProgramRange properties;
    // 분기점에만 뜻이 있다. 상태에는 상수 거짓을 적는다.
    AnimationProgramCondition condition;
    // outgoing의 범위다. 전이를 보는 순서다.
    AnimationProgramRange outgoing;
};

struct AnimationProgramTransition {
    uint32 nodeType = 0;
    AnimationProgramRange properties;
    // 목적지다. 상태 기계 안에서 0부터 센 상태의 번호다.
    uint32 target = 0;
    // 자동 전이에는 뜻이 없다. 상수 거짓을 적는다.
    AnimationProgramCondition condition;
    // 전이 그래프의 결과를 받는 상태 기계 노드의 pose 입력이다. 그래프가 없으면
    // NoAnimationInput이다.
    uint32 input = NoAnimationInput;
};

struct AnimationProgramMachine {
    // poses의 번호다. 종류가 StateMachine이다. 분기점이 아닌 상태의 k번째가 그 pose의 k번째
    // 입력이고, 그 뒤에 전이 그래프의 결과가 전이의 순서로 이어진다.
    uint32 pose = 0;
    // 상태 기계 안에서 0부터 센 번호다.
    uint32 entry = 0;
    // states와 transitions의 범위다.
    AnimationProgramRange states;
    AnimationProgramRange transitions;
};

struct AnimationProgramTables {
    explicit AnimationProgramTables(Allocator& allocator) noexcept
        : nodeTypes(allocator), references(allocator), parameters(allocator), constants(allocator),
          commands(allocator), requiredCommands(allocator), poses(allocator), machines(allocator),
          states(allocator), transitions(allocator), valueInputs(allocator), poseInputs(allocator),
          outgoing(allocator), properties(allocator) {
    }

    Array<AnimationProgramNodeType> nodeTypes;
    Array<AnimationReference> references;
    Array<AnimationProgramParameter> parameters;
    Array<AnimationProgramConstant> constants;
    Array<AnimationProgramCommand> commands;
    Array<uint32> requiredCommands;
    // 첫 원소가 그래프의 출력이다. 자세를 받는 노드가 주는 노드보다 앞에 있다.
    Array<AnimationProgramPose> poses;
    // pose 번호가 커지는 순서다.
    Array<AnimationProgramMachine> machines;
    Array<AnimationProgramState> states;
    Array<AnimationProgramTransition> transitions;

    // 위의 표가 범위로 가리킨다.
    Array<AnimationValueRef> valueInputs;
    Array<uint32> poseInputs;
    // 상태 기계 안에서 0부터 센 전이의 번호다.
    Array<uint32> outgoing;
    Array<uint8> properties;
};

} // namespace rocks
