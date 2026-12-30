#pragma once

#include <AnimationBudget/AnimationBudgetPriority.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <WorldIntegration/Components/PoseUpdateStep.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

class AnimationBudgetSubsystem;

// 애니메이션 예산을 나눠 쓰는 스켈레탈 메시다(Docs/Design/AnimationBudget 3.2절, UE
// USkeletalMeshComponentBudgeted). 화면에 캐릭터가 많은 게임에서 SkeletalMeshComponent 대신 쓴다.
// 덜 중요한 것은 pose를 몇 프레임에 한 번만 계산하고 그 사이를 보간하거나 그대로 둔다. 시간,
// 이벤트, root motion은 매 프레임 그대로 진행한다. World의 AnimationBudgetSubsystem을 켜야 일한다.
//
// 사용 예(시민은 거리로, 주인공은 언제나 매 프레임):
//   citizenMesh.autoCalculateSignificance = true;
//   AnimationBudgetPriority priority;
//   priority.neverSkip = true;
//   (void)heroMesh.SetBudgetPriority(priority);
//
// - 화면 밖에 있는 동안에는 visibilityBasedPoseTick을 따른다. 이 값의 기본은
//   OnlyTickAnimationCompositionsWhenNotRendered다. 예산을 켜지 않으면 화면 밖을 가리지 않는다.
// - leader pose로 이어진 컴포넌트는 한 묶음으로 다룬다. 모두 이 클래스여야 한다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Budgeted Skeletal Mesh", Category = "Rendering")
class ROCKS_ANIMATIONBUDGET_API BudgetedSkeletalMeshComponent : public SkeletalMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit BudgetedSkeletalMeshComponent(Allocator& allocator) noexcept;

    // 예산에서 받을 대우를 정한다(UE SetComponentSignificance). 다음 배분부터 쓴다. 등록하기 전에
    // 불러도 된다. autoCalculateSignificance가 참이면 significance는 쓰지 않는다. 오류: 중요도가
    // 유한하지 않으면 InvalidArgument이고 앞의 값이 남는다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetBudgetPriority(const AnimationBudgetPriority& priority) noexcept;

    const AnimationBudgetPriority& BudgetPriority() const noexcept {
        return priority_;
    }

    // 다음 Tick에 간격과 상관없이 pose를 계산하고 바로 보인다. 순간 이동이나 카메라 컷 앞에
    // 부른다. leader를 따르는 중이면 leader에 전한다. 화면 밖이라 계산하지 않는 동안에는 화면에
    // 돌아올 때 어차피 계산하므로 아무 일도 하지 않는다.
    //
    // 사용 예:
    //   (void)actor.SetActorLocation(checkpoint);
    //   mesh.RequestPoseNow();
    ROCKS_FUNCTION(ScriptCallable) void RequestPoseNow() noexcept;

    // 일을 줄이라고 알린 채인지다(workReductionChanged).
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsWorkReduced() const noexcept {
        return isWorkReduced_;
    }

    // 예산에 등록되어 있는지다.
    bool IsBudgeted() const noexcept {
        return budget_ != nullptr;
    }

    // 예산이 크게 모자라거나 화면 밖이면 true로, 여유가 돌아오면 false로 부른다(UE OnReduceWork).
    // 그림자나 천처럼 pose 말고 비싼 일을 끄고 켠다. 아무도 듣지 않으면 줄일 후보가 아니다.
    // 처리기에서 컴포넌트를 없애거나 등록을 풀어도 된다. 처리기가 여럿이어도 마지막에 받는 값은
    // IsWorkReduced()와 같다.
    //
    // 사용 예:
    //   (void)mesh.workReductionChanged.TryAddLambda(
    //       [&](bool reduced) noexcept { mesh.SetCastShadow(!reduced); });
    ROCKS_PROPERTY(ScriptAssignable, Category = "Animation Budget", Params = "reduced")
    Event<bool> workReductionChanged;

    // 시작할 때(OnStart) 스스로 등록한다. 거짓이면 AnimationBudgetSubsystem::Register를 부른다.
    ROCKS_PROPERTY(Edit, Category = "Animation Budget", DisplayName = "Auto Register",
                   Help = "Registers with the animation budget of the world when play starts.")
    bool autoRegister = true;

    // 중요도를 플레이어까지의 거리로 정한다. 식은 AnimationBudgetSubsystem::SetSignificanceFunction
    // 으로 바꾼다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Animation Budget",
                   DisplayName = "Auto Calculate Significance",
                   Help = "Sets the significance from the distance to the nearest player.")
    bool autoCalculateSignificance = false;

    // 자기 상자가 아니라 소유 Actor의 그려지는 컴포넌트 가운데 하나라도 보이면 화면에 있는 것으로
    // 본다. 작은 부품이 몸보다 먼저 멈추지 않는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Animation Budget",
                   DisplayName = "Use Owner Visibility",
                   Help = "Counts as on screen while any drawn component of the owner is on "
                          "screen.")
    bool useOwnerVisibility = false;

protected:
    void OnStart() noexcept override;
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    void OnEndPhysics() noexcept override;

private:
    friend class AnimationBudgetSubsystem;

    // 배분기가 이번 프레임의 할 일을 준다. 앞에서 계산하라고 한 것을 아직 하지 못했으면 이번에
    // 계산한다(BGD10).
    void TakeBudgetStep(const PoseUpdateStep& step, bool isPlanned) noexcept;
    // 예산을 쓰지 않는 컴포넌트처럼 움직이게 되돌린다.
    void ReleaseBudgetStep() noexcept;
    // 값을 바꾸고 알린다. 게임 코드를 부른다.
    void NotifyWorkReduction(bool reduced) noexcept;

    ROCKS_NATIVE() AnimationBudgetSubsystem* budget_ = nullptr;
    ROCKS_NATIVE() uint32 budgetSlot_ = 0;
    ROCKS_NATIVE() AnimationBudgetPriority priority_;
    // autoCalculateSignificance일 때의 중요도다.
    ROCKS_NATIVE() float calculatedSignificance_ = 0.0f;
    // 마지막으로 pose를 계산한 Tick이 쓴 시간이다(ms).
    ROCKS_NATIVE() float costMs_ = 0.0f;
    ROCKS_NATIVE() bool isCostMeasured_ = false;
    // 이번 Tick의 시간을 costMs_에 적었다. 물리 뒤의 마무리도 더한다.
    ROCKS_NATIVE() bool measuresEndPhysics_ = false;
    ROCKS_NATIVE() PoseUpdateStep budgetStep_;
    // budgetStep_을 받고 아직 Tick하지 않았다.
    ROCKS_NATIVE() bool isStepWaiting_ = false;
    // budgetStep_이 배분에 든 프레임의 것이다.
    ROCKS_NATIVE() bool isStepPlanned_ = false;
    ROCKS_NATIVE() bool isPoseRequested_ = false;
    ROCKS_NATIVE() bool isWorkReduced_ = false;
    // workReductionChanged를 부르는 중이다.
    ROCKS_NATIVE() bool isNotifying_ = false;
};

} // namespace rocks
