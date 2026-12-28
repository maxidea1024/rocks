#pragma once

#include <IkRig/IkRig.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <PoseRetarget/IkRetargetSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 원본의 손과 발의 자리를 목표로 IK rig를 푸는 step이다(Docs/Design/PoseRetarget 4.1절 — UE
// FIKRetargetRunIKRigOp).
ROCKS_CLASS(DisplayName = "IK")
class ROCKS_POSERETARGET_API IkRetargetStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit IkRetargetStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator), goalSteps(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    Span<const ObjectHandle> GoalSteps() const noexcept override {
        return goalSteps.View();
    }

    ObjectHandle GoalRig() const noexcept override {
        return rig.Handle();
    }

    // 목표와 솔버를 읽을 rig다. 비우면 리타깃의 대상 rig다. 사슬은 언제나 대상 rig의 것이다.
    ROCKS_PROPERTY(Edit, Category = "Settings") ObjectRef<IkRig> rig;
    ROCKS_PROPERTY(Edit, Category = "Settings") IkRetargetSettings settings;
    // 목표를 고치는 step이다. 적은 차례대로 돈다.
    ROCKS_PROPERTY(Edit, Category = "Goals") ObjectRefArray<RetargetGoalStepDefinition> goalSteps;
};

} // namespace rocks
