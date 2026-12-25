#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationPoseSpace.h>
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
};

struct AnimationProgramTables {
    explicit AnimationProgramTables(Allocator& allocator) noexcept
        : nodeTypes(allocator), references(allocator), parameters(allocator), constants(allocator),
          commands(allocator), requiredCommands(allocator), poses(allocator),
          valueInputs(allocator), poseInputs(allocator), properties(allocator) {
    }

    Array<AnimationProgramNodeType> nodeTypes;
    Array<AnimationReference> references;
    Array<AnimationProgramParameter> parameters;
    Array<AnimationProgramConstant> constants;
    Array<AnimationProgramCommand> commands;
    Array<uint32> requiredCommands;
    // 첫 원소가 그래프의 출력이다. 자세를 받는 노드가 주는 노드보다 앞에 있다.
    Array<AnimationProgramPose> poses;

    // 위의 표가 범위로 가리킨다.
    Array<AnimationValueRef> valueInputs;
    Array<uint32> poseInputs;
    Array<uint8> properties;
};

} // namespace rocks
