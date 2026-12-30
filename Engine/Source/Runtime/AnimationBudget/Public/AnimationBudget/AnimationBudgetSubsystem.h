#pragma once

#include <AnimationBudget/AnimationBudgetParameters.h>
#include <AnimationBudget/AnimationBudgetStats.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <World/World.h>

namespace rocks {

class BudgetedSkeletalMeshComponent;

namespace detail {
struct AnimationBudgetState;
} // namespace detail

// World의 스켈레탈 메시가 pose 계산에 쓰는 시간을 예산 안에 묶는다(Docs/Design/AnimationBudget
// 3.3절, UE FAnimationBudgetAllocator). 매 프레임 컴포넌트보다 먼저 돌아 어느 것이 이번에 pose를
// 계산할지 정한다. 게임과 Tryout World에 있고 전용 서버에는 없다.
//
// 사용 예(광장을 시작할 때):
//   if (auto* budget = world.GetSubsystem<AnimationBudgetSubsystem>()) {
//       budget->SetEnabled(true);
//   }
//
// - 켜기 전에는 아무 일도 하지 않는다. 콘솔 변수 animation_budget.enabled를 끄면 켜도 일하지
//   않는다.
// - 예산은 목표다. 모두 가장 드물게 계산해도 넘는 수면 넘는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ANIMATIONBUDGET_API AnimationBudgetSubsystem final : public WorldSubsystem {
public:
    // 컴포넌트의 중요도를 준다. 클수록 먼저 시간을 받는다.
    using SignificanceFunction = Delegate<float(BudgetedSkeletalMeshComponent&)>;

    explicit AnimationBudgetSubsystem(Allocator& allocator) noexcept;
    ~AnimationBudgetSubsystem() noexcept override;

    // World::Initialize에 넘기는 타입 항목이다. 엔진은 모듈이 올린다.
    static WorldSubsystemType Type() noexcept;

    // --- 켜기와 설정 ---

    // 이 World에서 예산을 쓴다. 기본은 꺼짐이다. 다음 프레임부터 반영한다. 끄면 모두 매 프레임
    // 계산으로 돌아가고 줄인 일도 되돌린다.
    void SetEnabled(bool enabled) noexcept {
        isEnabled_ = enabled;
    }

    // SetEnabled로 둔 값이다.
    bool IsEnabled() const noexcept {
        return isEnabled_;
    }

    // 콘솔 변수 대신 이 값을 쓴다. 범위를 벗어난 값은 자른다.
    void SetParameters(const AnimationBudgetParameters& parameters) noexcept {
        parameters_ = parameters.Clamped();
    }

    // 콘솔 변수의 값으로 돌아간다.
    void ResetParameters() noexcept {
        parameters_.Reset();
    }

    // 예산에 넣을 다른 애니메이션 시간을 더한다(ms). 다음 배분이 그만큼 뺀다. 예: 천이나 군중을
    // 따로 계산하는 게임 코드가 프레임마다 부른다. 오류: 유한하지 않거나 음수면 InvalidArgument.
    Result<void> AddExternalTime(float milliseconds) noexcept;

    // AddExternalTime이 받는 값인지다.
    static bool IsValidTime(float milliseconds) noexcept;

    // autoCalculateSignificance인 컴포넌트의 중요도를 정하는 함수를 바꾼다. 비어 있으면 거리로
    // 정한다. 유한하지 않은 값을 주면 0으로 본다. 함수 안에서 불러도 되고, 그때는 다음 프레임부터
    // 쓴다.
    //
    // 사용 예(말하고 있는 시민을 먼저):
    //   budget->SetSignificanceFunction(AnimationBudgetSubsystem::SignificanceFunction::CreateLambda(
    //       [](BudgetedSkeletalMeshComponent& mesh) noexcept { return IsTalking(mesh) ? 2.0f
    //       : 1.0f; }));
    void SetSignificanceFunction(SignificanceFunction&& function) noexcept;

    // --- 등록 ---

    // 컴포넌트를 배분에 넣는다. autoRegister가 참이면 컴포넌트가 스스로 한다. 이미 등록했으면
    // 성공이다. 오류: 이 World의 것이 아니면 InvalidArgument. OutOfMemory(매 프레임 계산한다).
    Result<void> Register(BudgetedSkeletalMeshComponent& component) noexcept;

    // 배분에서 뺀다. 다음 Tick부터 매 프레임 계산한다. 일을 줄인 채면 되돌리라고 알린다. 등록하지
    // 않은 것이면 아무 일도 하지 않는다.
    void Unregister(BudgetedSkeletalMeshComponent& component) noexcept;

    // 마지막 배분의 결과다. 일하지 않는 동안은 모두 0이다.
    const AnimationBudgetStats& Stats() const noexcept {
        return stats_;
    }

    // 다음 배분이 쓸 설정이다. SetParameters로 둔 값이거나 콘솔 변수의 값이다.
    AnimationBudgetParameters CurrentParameters() const noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void PostInitialize(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;
    void OnTickFunction(World& world, uint8 function, const TickContext& context) noexcept override;

private:
    friend class AnimationBudgetDebugText;
    friend class BudgetedSkeletalMeshComponent;

    // 지금 배분하고 있는지다. 켜고 끄기는 배분기의 Tick에서만 바뀐다.
    bool IsDistributing() const noexcept {
        return isDistributing_;
    }

    // 이 프레임을 배분했는지다. 멈춘 World에서는 배분기가 돌지 않으므로, tickWhenPaused인
    // 컴포넌트는 예산을 쓰지 않는 것처럼 움직인다.
    bool HasPlannedFrame() const noexcept {
        return isDistributing_ && plannedFrame_ == world_->Clock().FrameIndex();
    }

    void AddSpentTime(uint64 nanoseconds) noexcept {
        spentNanoseconds_ += nanoseconds;
    }

    // 모두 매 프레임 계산으로 되돌린다.
    void StopDistributing(World& world) noexcept;
    // 중요도를 정하는 함수를 부른다. 게임 코드가 돈다.
    void CalculateSignificance(World& world) noexcept;
    // 컴포넌트마다 입력을 적고 묶음으로 모은다.
    void GatherGroups(World& world) noexcept;
    void GatherComponent(World& world, uint32 slot,
                         BudgetedSkeletalMeshComponent& component) noexcept;
    // component를 이끄는 것의 자리다. 이끄는 것이 등록되지 않았으면 None이다.
    uint32 RootSlotOf(World& world, uint32 slot,
                      const BudgetedSkeletalMeshComponent& component) noexcept;
    bool IsSeen(World& world, const BudgetedSkeletalMeshComponent& component) noexcept;
    // 결과를 컴포넌트에 넘기고, 알릴 것을 적어 둔다.
    void ApplySteps(World& world) noexcept;
    // 적어 둔 것을 알린다. 게임 코드가 돈다.
    void SendNotices(World& world) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    UniquePtr<detail::AnimationBudgetState> state_;
    SignificanceFunction significance_;
    // significance_를 부르는 동안 받은 새 함수다.
    Optional<SignificanceFunction> nextSignificance_;
    Optional<AnimationBudgetParameters> parameters_;
    AnimationBudgetStats stats_;
    // 시간 배율과 상관없이 흐른 시간이다.
    double seconds_ = 0.0;
    uint64 spentNanoseconds_ = 0;
    uint64 plannedFrame_ = 0;
    float externalMs_ = 0.0f;
    bool isEnabled_ = false;
    bool isDistributing_ = false;
    bool isCalculating_ = false;
};

} // namespace rocks

// 다른 모듈이 GetSubsystem으로 찾는다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AnimationBudgetSubsystem, ROCKS_ANIMATIONBUDGET_API)
