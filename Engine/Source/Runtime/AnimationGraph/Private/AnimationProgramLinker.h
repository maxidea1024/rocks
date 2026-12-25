#pragma once

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 표를 확인하며 실행하는 프로그램을 채운다(Docs/Design/AnimationGraph 13.9절). 한 번 쓰고 버린다.
class AnimationProgramLinker {
public:
    AnimationProgramLinker(const AnimationProgramTables& tables, const AnimationNodeRegistry& nodes,
                           NamePool& names, Allocator& allocator,
                           AnimationGraphProgram& program) noexcept
        : tables_(tables), nodes_(nodes), names_(names), allocator_(allocator), program_(program),
          resultTypes_(allocator), resultCommands_(allocator), pins_(allocator) {
    }

    Result<void> Link() noexcept;

private:
    Result<void> LinkNodeTypes() noexcept;
    Result<void> LinkReferences() noexcept;
    Result<void> LinkParameters() noexcept;
    Result<void> LinkConstants() noexcept;
    Result<void> LinkCommands() noexcept;
    Result<void> LinkCommand(uint32 index, AnimationValueCommand& out) noexcept;
    Result<void> LinkPoses() noexcept;
    Result<void> LinkPose(uint32 index, AnimationPoseNode& out) noexcept;
    Result<void> CheckPoseUses(Span<const AnimationPoseNode> poses) noexcept;
    Result<void> CheckPoseSpaces(Span<const AnimationPoseNode> poses) noexcept;
    Result<void> FindComponentInertia(Span<const AnimationPoseNode> poses) noexcept;
    Result<void> CheckRequired(Span<const AnimationPoseNode> poses) noexcept;

    // 노드의 속성을 확인하고 설정을 만든다. 핀은 pins_에 남는다.
    Result<const void*> LinkNode(uint32 nodeType, AnimationProgramRange properties) noexcept;
    // 결과의 종류를 정하는 에셋을 찾는다. 클립이나 블렌드가 정확히 하나여야 한다.
    Result<uint32> FindPoseAsset(const AnimationNodeType& type,
                                 AnimationProgramRange properties) noexcept;
    // 값 입력이 pins_의 값 입력 핀과 수와 타입이 같은지 본다. resultLimit보다 앞의 결과만 가리킬 수
    // 있다.
    bool CheckInputs(Span<const AnimationValueRef> inputs, uint32 resultLimit) const noexcept;
    // 가리키는 값의 타입이다. 표 밖이면 거짓이다.
    bool FindType(AnimationValueRef ref, uint32 resultLimit,
                  AnimationValueType& type) const noexcept;

    const AnimationProgramTables& tables_;
    const AnimationNodeRegistry& nodes_;
    NamePool& names_;
    Allocator& allocator_;
    AnimationGraphProgram& program_;
    Array<AnimationValueType> resultTypes_;
    // 결과 자리를 만드는 명령의 번호다.
    Array<uint32> resultCommands_;
    AnimationNodePinList pins_;
};

} // namespace rocks
