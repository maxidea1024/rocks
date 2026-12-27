#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <PoseRetarget/RetargetDrivenFieldList.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

class RetargetChainEdit;
class RetargetStepCreateContext;
class RetargetValidateContext;

// IK step에 넣는 목표 step 하나를 적는 하위 객체다(Docs/Design/PoseRetarget 5.1절 — UE에서 Run IK
// Rig op의 자식 op). 종류를 더하려면 RetargetStepDefinition처럼 상속한다.
ROCKS_CLASS(Abstract)
class ROCKS_POSERETARGET_API RetargetGoalStepDefinition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RetargetGoalStepDefinition(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 프로필과 편집기가 부르는 이름이다. 에셋의 모든 step과 목표 step 가운데 하나여야 한다.
    ROCKS_PROPERTY(Edit, Category = "Step") Name name;
    // 거짓이면 이 step을 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Step", DisplayName = "Enabled") bool isEnabled = true;
    // 메시의 LOD가 이 값보다 크면 쉰다. −1이면 IK step과 함께 돈다.
    ROCKS_PROPERTY(Edit, Category = "Step", Min = -1, DisplayName = "LOD Limit")
    int32 lodLimit = -1;

    // 설정을 복사한, 아직 메시에 연결하지 않은 step을 만든다. 오류나 빈 포인터면 이 step이 빠진다
    // (OutOfMemory면 실행 사본 만들기가 실패한다).
    virtual Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept = 0;

    // 잘못 적은 칸을 context에 알린다. 꺼져 있고 매 프레임 켜질 수도 없는 step은 부르지 않는다.
    virtual void Validate(RetargetValidateContext& context) const noexcept = 0;

    // 사슬을 적는 칸을 모두 edit에 준다(RetargetStepDefinition::EditChains).
    virtual Result<void> EditChains(RetargetChainEdit& edit) noexcept {
        (void)edit;
        return Result<void>::Success();
    }

    // 프로필이 커브나 게임 값에 이을 수 있는 칸이다. 적은 칸은 만든 step의 CreateDrivenSettings가
    // 받아야 한다. 글자는 정적이어야 한다. isEnabled는 적지 않아도 이을 수 있다.
    virtual RetargetDrivenFieldList DrivenFields() const noexcept {
        return {};
    }
};

} // namespace rocks
