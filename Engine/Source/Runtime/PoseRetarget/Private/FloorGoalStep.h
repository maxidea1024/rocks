#pragma once

#include "GoalChainBinding.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/FloorGoalSettings.h>
#include <PoseRetarget/FloorGoalStepSettings.h>
#include <PoseRetarget/FloorToeSettings.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

// 발의 목표를 바닥에 맞추고, IK가 끝난 뒤 발가락을 바닥 위로 굽힌다(Docs/Design/PoseRetarget
// 4.2절 — UE FIKRetargetFloorConstraintOp).
class ROCKS_POSERETARGET_API FloorGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const FloorGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit FloorGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator), feet_(allocator), toes_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;
    bool Finish(RetargetFrame& frame, Span<const RetargetGoal> goals,
                RetargetStepWork& work) const noexcept override;
    const void* MemoryKind() const noexcept override;
    void CarryMemory(const RetargetGoalStep& before, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override;

private:
    static constexpr usize CornerCount = 4;

    // 리타깃 pose에서 잰 발이다.
    struct Foot {
        // 발바닥의 네 끝이다. 목표의 자리에서, 목표의 축으로 잰다.
        Vec3d corners[CornerCount];
        // 대상의 발이 원본보다 높은 만큼이다(cm).
        double heightOffset = 0.0;
    };

    // 리타깃 pose에서 잰 발가락이다. 자리와 축은 발가락 본에서, 본의 축으로 잰다.
    struct Toe {
        // settings_.toes의 번호다. 한 본을 여러 번 적을 수 있다.
        uint32 entry = 0;
        uint32 bone = 0;
        // chains_의 번호다.
        uint32 chain = 0;
        Vec3d end = Vec3d::Zero();
        // 이 축 둘레로 양의 각을 돌리면 끝이 올라간다. 길이가 1이다.
        Vec3d axis = Vec3d::UnitX();
    };

    Foot MeasureFoot(const RetargetGoalBindContext& context,
                     const GoalChainBinding<FloorGoalSettings>& entry) const noexcept;
    Result<void> BindToes(RetargetGoalBindContext& context) noexcept;

    FloorGoalStepSettings settings_;
    Array<GoalChainBinding<FloorGoalSettings>> chains_;
    // chains_와 같은 차례다.
    Array<Foot> feet_;
    Array<Toe> toes_;
};

} // namespace rocks
