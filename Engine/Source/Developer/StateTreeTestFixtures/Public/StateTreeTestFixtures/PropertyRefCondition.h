#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

namespace rocks::state_tree_fixture {

// property ref 시험 condition이다(Docs/Design/StateTree 8.8절). instance data는 시험이 defaults에
// 둔 값이고(값은 컴파일 동안 살아 있어야 한다), 실행 노드는 평가마다 callback을 부르고 늘 참이다.
ROCKS_CLASS()
class PropertyRefCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit PropertyRefCondition(Allocator& allocator) noexcept : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_NATIVE() StateTreeInstanceDefaults defaults;
    ROCKS_NATIVE() PropertyRefCallback* callback = nullptr;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
