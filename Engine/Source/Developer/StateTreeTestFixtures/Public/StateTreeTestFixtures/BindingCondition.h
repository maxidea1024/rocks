#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeCondition.h>

namespace rocks::state_tree_fixture {

// property binding 컴파일 시험 condition다(Docs/Design/StateTree 7.10절). instance data는 시험이
// defaults에 둔 값(형식 id와 시험이 쥔 값 주소)이다 — 빈 값이면 instance가 없다.
//
// 사용 예:
//   BindingValues values(allocator);
//   node->defaults = StateTreeInstanceDefaults::Of(values);
ROCKS_CLASS()
class BindingCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit BindingCondition(Allocator& allocator) noexcept : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // instance 기본값이다(시험이 정한다 — 저장하지 않는다, 값은 컴파일 동안 살아 있어야 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults defaults;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
