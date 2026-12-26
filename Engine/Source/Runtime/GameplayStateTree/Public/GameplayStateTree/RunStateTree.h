#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct StateTreeSoftReference;
class World;

// actor가 reference의 tree를 처음부터 돌리게 한다(UE
// UGameplayStateTreeBlueprintFunctionLibrary::RunStateTree — Docs/Design/StateTree 13.8절).
// actor가 가진 StateTreeComponent를 쓰고(AI Controller면 brain이 그것일 때만) 없으면 더한다. AI
// Controller면 그 컴포넌트를 brain으로 지정한다. 도는 tree는 멈춘다. 컴포넌트가 이미 시작했으면
// 에셋을 로드한 뒤 바로 돌고, 아니면 시작할 때 돈다.
//
// 사용 예:
//   StateTreeSoftReference guard(allocator);
//   static_cast<void>(guard.asset.TryAssign(guardTreeId, {}));
//   auto brain = RunStateTree(world, controller, guard);
//
// 결과: 돌릴 컴포넌트다. 오류: actor가 Actor가 아니거나 reference가 비었으면 Warning 뒤
// InvalidArgument, 노드 콜백 안에서 그 자신의 tree를 바꾸면 Warning 뒤 Busy(도는 tree는 그대로다),
// 더하기·지정·바꾸기의 오류는 그 오류. 바꾸기가 할당에 실패하면 돌던 tree는 이미 멈췄다. 스레드:
// World의 게임 스레드 전용이다. actor나 그 컴포넌트를 빌린 채로 부르지 않는다.
ROCKS_GAMEPLAYSTATETREE_API Result<ObjectHandle>
RunStateTree(World& world, ObjectHandle actor, const StateTreeSoftReference& reference) noexcept;

} // namespace rocks
