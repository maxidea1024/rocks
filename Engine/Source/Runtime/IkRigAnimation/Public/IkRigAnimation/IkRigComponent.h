#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkGoal.h>
#include <IkRigAnimation/IkGoalInput.h>
#include <IkRigAnimation/IkGoalScriptValue.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>
#include <WorldIntegration/Components/IAnimationInputSource.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

namespace detail {
class IkGoalDrawSource;
} // namespace detail

// 소유 Actor의 스켈레탈 메시가 쓰는 IK 목표를 담는다(Docs/Design/IkRig 5.3절, UE
// UIKRigComponent). 풀이는 메시의 애니메이션 그래프에 있는 IK Rig 노드가 한다. 노드가 핀으로 받은
// 같은 이름의 목표를 이긴다.
//
// 사용 예:
//   IkGoal hand;
//   hand.name = names.leftHand;
//   hand.positionSpace = IkGoalSpace::World;
//   hand.position = handle.WorldLocation();
//   hand.rotationAlpha = 0.0f;                      // 손의 회전은 애니메이션 그대로
//   if (auto set = ikRig.SetGoal(hand); !set) { ... }
//   ...
//   (void)ikRig.ClearGoal(names.leftHand);          // 손을 놓는다
//
// 목표는 지울 때까지 남고 저장하지 않는다. 노드는 준 자리로 바로 가므로 부드럽게 옮기는 일은 게임이
// 한다. 컴포넌트를 꺼도(SetEnabled(false)) 목표는 계속 준다. 메시 하나는 이 컴포넌트 하나만
// 듣는다. 둘이 주면 먼저 더한 것을 쓴다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "IK Rig", Category = "Animation")
class ROCKS_IKRIGANIMATION_API IkRigComponent : public Component, public IAnimationInputSource {
    ROCKS_GENERATED_BODY()

public:
    explicit IkRigComponent(Allocator& allocator) noexcept;
    ~IkRigComponent() noexcept override;

    // 이름이 같은 목표를 바꾸거나 더한다. 다음 평가부터 쓴다. rig에 없는 이름이어도 성공이다.
    // 오류: 이름이 비었거나 값이 유한하지 않거나 회전의 크기가 0이면 InvalidArgument, OutOfMemory
    // (둘 다 앞의 값이 남는다).
    Result<void> SetGoal(const IkGoal& goal) noexcept;

    // 목표를 지운다. 본은 핀의 목표나 애니메이션으로 돌아간다. 없었으면 거짓이다.
    bool ClearGoal(Name name) noexcept;

    // 자리는 남기므로 매 프레임 지우고 다시 주어도 할당하지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void ClearGoals() noexcept;

    bool HasGoal(Name name) const noexcept;

    // 담은 목표다. 순서는 뜻이 없다. 목표를 바꾸기 전까지 유효하다.
    Span<const IkGoal> Goals() const noexcept {
        return goals_.View();
    }

    // 이 메시에만 준다. 비우면 소유 Actor의 모든 스켈레탈 메시에 준다. 정한 메시가 없어지면 아무
    // 메시에도 주지 않는다. 다른 Actor의 메시에는 주지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetTargetMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept;

    // 목표를 화면에 그린다. 디버그 그리기가 빠지는 빌드에서는 아무것도 그리지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void SetDrawsGoals(bool draws) noexcept;

    // 지금 그리는지다. 콘솔 변수 animation.ik_rig.draw_goals를 켜도 참이다.
    bool IsDrawingGoals() const noexcept;

    void ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                AnimationNodeInputs& out) noexcept override;

    // --- Sparks ---

    // 오류는 SetGoal과 같고, 이름을 넣을 수 없으면 이름 pool의 오류다. World에 없거나 World에 이름
    // pool이 없으면 Unsupported다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetGoal")
    Result<void> ScriptSetGoal(const IkGoalScriptValue& goal) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ClearGoal")
    bool ScriptClearGoal(StringView name) noexcept;

    ROCKS_PROPERTY(Edit, Category = "IK Rig",
                   Help = "Skeletal mesh that uses the goals; empty gives them to every skeletal "
                          "mesh of the actor.")
    WeakObjectRef<SkeletalMeshComponent> targetMesh;
    ROCKS_PROPERTY(Edit, Category = "IK Rig", DisplayName = "Draw Goals",
                   Help = "Draws the goals, the blended goals and the distance left to the bones.")
    bool drawsGoals = false;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    IkGoal* FindGoal(Name name) noexcept;
    void WarnUnused(const SkeletalMeshComponent& mesh, const char* reason) noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() Array<IkGoal> goals_;
    // 노드가 평가하는 동안 가리킨다.
    ROCKS_NATIVE() IkGoalInput input_;
    ROCKS_NATIVE() UniquePtr<detail::IkGoalDrawSource> drawing_;
    // 다른 컴포넌트가 먼저 주었다고 알렸다.
    ROCKS_NATIVE() bool warnedUnused_ = false;
};

} // namespace rocks
