#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetDrivenFieldList.h>
#include <PoseRetarget/RetargetPoseField.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

class RetargetChainEdit;
class RetargetStepCreateContext;
class RetargetValidateContext;

// 리타깃 에셋에 step 하나를 적는 하위 객체다(Docs/Design/PoseRetarget 5.1절 — UE
// FIKRetargetOpBase와 그 설정). step 종류를 더하려면 상속한다. 프로필이 값을 바꾸면 저장되는 칸만
// 옮긴 사본에서 Validate와 CreateStep을 부른다. 그래서 설정은 모두 저장되는 ROCKS_PROPERTY여야
// 한다.
//
//   ROCKS_CLASS()
//   class LiftHeadStepDefinition final : public RetargetStepDefinition {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit LiftHeadStepDefinition(Allocator& allocator) noexcept
//           : RetargetStepDefinition(allocator) {}
//       ROCKS_PROPERTY(Edit, Category = "Lift") LiftHeadSettings settings;
//       Result<UniquePtr<RetargetStep>>
//       CreateStep(RetargetStepCreateContext& context) const noexcept override;
//       void Validate(RetargetValidateContext& context) const noexcept override;
//   };
//
//   // .cpp에서 RetargetValidateContext.h와 설정의 생성 헤더를 include한다.
//   void LiftHeadStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
//       context.Check("settings", settings); // 값과, 목록의 항목에 있는 chain(대상 rig의 사슬)
//       context.NeedBone("settings.headBone", settings.headBone);
//   }
ROCKS_CLASS(Abstract)
class ROCKS_POSERETARGET_API RetargetStepDefinition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RetargetStepDefinition(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 프로필과 편집기가 부르는 이름이다. 에셋의 모든 step과 목표 step 가운데 하나여야 한다.
    ROCKS_PROPERTY(Edit, Category = "Step") Name name;
    // 거짓이면 이 step을 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Step", DisplayName = "Enabled") bool isEnabled = true;
    // 메시의 LOD가 이 값보다 크면 쉰다. −1이면 늘 돈다.
    ROCKS_PROPERTY(Edit, Category = "Step", Min = -1, DisplayName = "LOD Limit")
    int32 lodLimit = -1;

    // 설정을 복사한, 아직 메시에 연결하지 않은 step을 만든다. 오류나 빈 포인터면 이 step이 빠진다
    // (OutOfMemory면 실행 사본 만들기가 실패한다).
    virtual Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept = 0;

    // 잘못 적은 칸을 context에 알린다. 꺼져 있고 매 프레임 켜질 수도 없는 step은 부르지 않는다.
    // 목표 step은 부르는 쪽이 따로 검사한다.
    virtual void Validate(RetargetValidateContext& context) const noexcept = 0;

    // 사슬을 적는 칸을 모두 edit에 준다. 편집기가 목록을 채우고 사슬의 이름을 바꿀 때 부른다
    // (RetargetChainEdit, PoseRetargetEdit.h). 사슬을 적지 않는 step은 만들지 않는다.
    virtual Result<void> EditChains(RetargetChainEdit& edit) noexcept {
        (void)edit;
        return Result<void>::Success();
    }

    // 프로필이 커브나 게임 값에 이을 수 있는 칸이다. 적은 칸은 만든 step의 CreateDrivenSettings가
    // 받아야 한다. 글자는 정적이어야 한다. isEnabled는 적지 않아도 이을 수 있다.
    virtual RetargetDrivenFieldList DrivenFields() const noexcept {
        return {};
    }

    // 대상의 리타깃 pose 하나를 이름으로 적는 칸이다. 편집기가 pose의 이름을 바꿀 때 따라 고친다
    // (RenameRetargetPose). 적지 않는 step은 만들지 않는다.
    //
    //   RetargetPoseField TargetPoseField() noexcept override {
    //       return {"settings.pose", &settings.pose};
    //   }
    virtual RetargetPoseField TargetPoseField() noexcept {
        return {};
    }

    // 안에 든 목표 step(RetargetGoalStepDefinition)이다. 검사가 이름과 칸을 보고, 편집 함수가
    // 사슬을 고친다. 실행용 목표 step은 CreateStep이 스스로 만든다.
    virtual Span<const ObjectHandle> GoalSteps() const noexcept {
        return {};
    }

    // 목표를 읽을 IkRig다. 비우면 리타깃의 대상 rig다. 목록에 넣을 사슬을 고를 때 쓴다.
    virtual ObjectHandle GoalRig() const noexcept {
        return {};
    }
};

} // namespace rocks
