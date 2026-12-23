#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTask.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>

namespace rocks::state_tree_fixture {

// property ref 시험 task다(Docs/Design/StateTree 8.8절). instance data는 시험이 defaults에 둔
// 값이고 (값은 컴파일 동안 살아 있어야 한다) 비면 저장되는 saved다. 실행 노드는 콜백마다 callback을
// 부르고 늘 Running이다.
ROCKS_CLASS()
class PropertyRefTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit PropertyRefTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // defaults가 비었을 때의 instance 기본값이다(패키지 왕복 뒤 ref가 형식을 지키는지 본다).
    ROCKS_PROPERTY(Edit, Category = "Test") PropertyRefRequiredData saved;
    ROCKS_NATIVE() StateTreeInstanceDefaults defaults;
    ROCKS_NATIVE() PropertyRefCallback* callback = nullptr;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
