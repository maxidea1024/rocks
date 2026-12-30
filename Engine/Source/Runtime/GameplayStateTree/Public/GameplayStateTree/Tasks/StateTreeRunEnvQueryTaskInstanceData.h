#pragma once

#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <StateTree/StateTreePropertyRef.h>
#include <World/Actor.h>

namespace rocks {

// StateTreeRunEnvQueryTask의 매개변수와 진행 상태다(UE FStateTreeRunEnvQueryInstanceData).
// binding은 매개변수에만 닿는다.
ROCKS_STRUCT()
struct ROCKS_GAMEPLAYSTATETREE_API StateTreeRunEnvQueryTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeRunEnvQueryTaskInstanceData(Allocator& allocator) noexcept;

    // 결과를 쓸 자리다. Vec3d·WeakObjectRef<Actor>면 가장 좋은 것 하나, 그 배열이면 모두 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Out") StateTreePropertyRef result;
    // 질의의 주인이다. 질의는 이 Actor를 기준으로 찾는다.
    ROCKS_PROPERTY(Edit, Category = "Context", BindContext) WeakObjectRef<Actor> queryOwner;
    // 질의에 넘길 매개변수 값이다. 값만 쓰고 blackboard key는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Array<AiDynamicParam> queryConfig;
    // 결과를 고르는 방식이다. 배열로 받으려면 AllMatching으로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    EnvQueryRunMode runMode = EnvQueryRunMode::SingleResult;

    // 도는 질의의 번호다.
    ROCKS_NATIVE() int32 queryId = EnvQueryInvalidId;
};

} // namespace rocks
