#pragma once

#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <ControlRig/RigNodeContext.h>

namespace rocks {

// 실행 노드의 함수가 받는 문맥이다. 계층을 바꿀 수 있다.
class ROCKS_CONTROLRIG_API RigExecutionContext final : public RigNodeContext {
public:
    RigHierarchy& Hierarchy() const noexcept {
        return *hierarchy_;
    }

    // 요소를 더하고 빼는 쪽이다. Construction이 아니면 NotAllowed를 알리고 nullptr이다. 구조를
    // 바꾸면 전에 찾은 요소의 번호는 낡는다.
    RigHierarchyBuilder* Builder() noexcept;

private:
    friend class RigProgramRunner;

    explicit RigExecutionContext(RigHierarchy& hierarchy) noexcept : builder_(hierarchy) {
        hierarchy_ = &hierarchy;
    }

    RigHierarchyBuilder builder_;
};

} // namespace rocks
