#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

namespace rocks {

class StateTreeBuildContext;
class StateTreeExecutionContext;
class World;

// 노드가 World에 닿는 길이다(UE FStateTreeExecutionContext::GetWorld·GetOwner — Docs/Design/
// StateTree 12.2절, SRD111). StateTree 모듈은 World를 모르므로, tree를 돌리는 컴포넌트가 이것을
// 실행 문맥의 객체 접근으로 준다.
//
// 사용 예(노드):
//   Result<UniquePtr<StateTreeRuntimeNode>>
//   MyTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
//       if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
//           return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(needed.Error());
//       }
//       return context.MakeNode<MyTaskRuntime>();
//   }
//   // 실행 노드의 콜백
//   const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(context);
//   auto moved = access.GetWorld().With<Actor>(access.Owner(), [](Actor& actor) noexcept { ... });
//
// 스레드: World의 게임 스레드 전용이다. world는 이 값보다 오래 살아야 한다.
class ROCKS_GAMEPLAYSTATETREE_API StateTreeWorldAccess final : public StateTreeObjectAccess {
public:
    // owner는 tree를 돌리는 컴포넌트의 주인 Actor다.
    StateTreeWorldAccess(World& world, ObjectHandle owner) noexcept;

    // 지금 노드가 도는 World의 접근이다. 노드를 만들 때 Require를 부르지 않았고 실행이 World
    // 접근을 주지 않았으면 Fatal이다.
    static const StateTreeWorldAccess& Of(const StateTreeExecutionContext& context) noexcept;

    // 만드는 노드가 World 접근을 쓴다고 알린다. World 접근이 없는 실행은 이 tree를 시작하지
    // 못한다. 오류: 할당 실패.
    static Result<void> Require(StateTreeBuildContext& context) noexcept;

    World& GetWorld() const noexcept {
        return world_;
    }

    // tree를 돌리는 Actor다. AI Controller에 붙은 컴포넌트면 조종하는 Pawn이 아니라 Controller다.
    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    // 파괴를 기다리는 Actor와 Component도 없는 것이다(UE IsValid).
    StateTreeObjectState Inspect(ObjectHandle object) const noexcept override;

    // Actor의 위치다. 없거나 Actor가 아니면 0이다.
    Vec3d ActorLocation(ObjectHandle actor) const noexcept;

    const void* FindServiceByKey(const void* key) const noexcept override;

private:
    World& world_;
    ObjectHandle owner_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::StateTreeWorldAccess, ROCKS_GAMEPLAYSTATETREE_API)
