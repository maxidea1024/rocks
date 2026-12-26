#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

namespace rocks {

class AssetManager;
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
    ObjectHandle Owner() const noexcept override {
        return owner_;
    }

    // tree를 멈추는 동안, 파괴를 기다리는 주인과 actor(tree가 움직이던 Actor)와 그 컴포넌트를 아직
    // 있는 것으로 본다. 나가는 노드가 정리할 대상이다(Docs/Design/StateTree 12.2절). EndExit로
    // 끝낸다.
    void BeginExit(ObjectHandle actor) noexcept {
        exiting_ = true;
        exitActor_ = actor;
    }

    void EndExit() noexcept {
        exiting_ = false;
        exitActor_ = {};
    }

    // BeginExit가 준 Actor다. 멈추는 중이 아니면 빈 handle이다.
    ObjectHandle ExitActor() const noexcept {
        return exitActor_;
    }

    // 파괴를 기다리는 Actor와 Component도 없는 것이다(UE IsValid). BeginExit 안에서는 예외가 있다.
    StateTreeObjectState Inspect(ObjectHandle object) const noexcept override;

    // World가 쓰는 AssetManager가 이미 로드한 객체다(Docs/Design/StateTree 12.10절). 언어별 판이
    // 있으면 지금 언어의 판이다.
    Result<ObjectHandle> FindLoaded(const SoftObjectRef<Object>& reference) const noexcept override;

    // 언어별 판의 객체는 원본 에셋을 가리키는 참조가 된다(UE의 패키지 이름은 언어와 무관하다).
    Result<void> MakeSoftReference(ObjectHandle object,
                                   SoftObjectRef<Object>& out) const noexcept override;

    // Actor의 위치다. 없거나 Actor가 아니면 0이다.
    Vec3d ActorLocation(ObjectHandle actor) const noexcept;

    const void* FindServiceByKey(const void* key) const noexcept override;

protected:
    // 로드된 에셋은 AssetManager의 registry에 있다.
    StateTreeObjectHome HomeOf(ObjectHandle object) const noexcept override;

private:
    // World가 쓰는 AssetManager다. 없으면 null이다.
    AssetManager* Assets() const noexcept;

    bool IsLeaving(ObjectHandle object) const noexcept;

    World& world_;
    ObjectHandle owner_;
    ObjectHandle exitActor_;
    bool exiting_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::StateTreeWorldAccess, ROCKS_GAMEPLAYSTATETREE_API)
