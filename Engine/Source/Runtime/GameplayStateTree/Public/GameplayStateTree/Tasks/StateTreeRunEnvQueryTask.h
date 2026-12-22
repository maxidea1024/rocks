#pragma once

#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTask.h>

namespace rocks {

class EnvQuery;

// EQS 질의를 돌려 결과를 property ref가 가리키는 자리에 쓰는 task다(UE FStateTreeRunEnvQueryTask —
// Docs/Design/StateTree 12.8절). 결과를 찾으면 성공, 없으면 실패로 끝난다. 질의는 여러 frame에
// 걸쳐 돌고, 상태를 나가면 멈춘다. AI가 아닌 Actor의 tree에서도 쓴다.
//
// 사용 예: 부모 상태에 매개변수 Cover(Vec3d)를 두고 자식 둘을 놓는다. "FindCover"는 이 task의
// result를 Cover에 묶고, 성공하면 "Hide"로 간다. "Hide"의 MoveTo는 destination을 Cover에 묶는다.
//
// 편집기는 queryTemplate을 바꾸면 CollectEnvQueryParams(assets, access, query,
// instance.queryConfig)로 매개변수 목록을 맞춘다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeRunEnvQueryTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeRunEnvQueryTask(Allocator& allocator) noexcept
        : StateTreeTask(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 돌릴 질의 에셋이다. 컴파일이 실행 형태로 바꿔 두므로 실행 중에는 바꿀 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") ObjectRef<EnvQuery> queryTemplate;
    // 묶지 않은 매개변수의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeRunEnvQueryTaskInstanceData instance;
};

} // namespace rocks
