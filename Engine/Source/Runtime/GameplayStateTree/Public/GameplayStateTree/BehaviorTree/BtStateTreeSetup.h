#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeTemplate.h>
#include <Tags/Tag.h>

namespace rocks {

class BehaviorTreeComponent;
class StateTreeExecutionContext;

// tree가 바라는 문맥 data를 더 넣는 함수다. 시작, Tick, 멈춤 때마다 부른다. tag는 task의
// injectionTag다(UE UBTTask_RunDynamicStateTree::FSetContextDataDelegate).
using BtStateTreeContextDelegate = Delegate<void(
    StateTreeExecutionContext& context, BehaviorTreeComponent& owner, const tags::Tag& tag)>;

// behavior tree task가 돌릴 StateTree와 도는 방법이다(Docs/Design/StateTree 12.9절). 만든 뒤에는
// 바꾸지 않고 SharedPtr로 나눈다. BtTaskRunDynamicStateTree::SetDynamicStateTree에 준다.
struct BtStateTreeSetup {
    // UBTTask_RunDynamicStateTree의 기본 간격이다.
    static constexpr float DefaultInterval = 1.0f;

    explicit BtStateTreeSetup(Allocator& allocator) noexcept : linked(allocator) {
    }

    SharedPtr<const StateTreeTemplate> templ;
    // templ이 LinkedAsset 상태와 노드로 부르는 에셋들의 template이다.
    Array<SharedPtr<const StateTreeTemplate>> linked;
    // 전역 매개변수다(MakeStateTreeGlobalParameters). 비면 에셋의 기본값이다.
    PropertyBag parameters;
    // 비면 StateTreeActorContext가 주는 것만 쓴다.
    BtStateTreeContextDelegate setContextData;
    // Tick 사이 시간과 그 편차(초, ±)다.
    float interval = DefaultInterval;
    float randomDeviation = 0.0f;
};

} // namespace rocks
