#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkSolver.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class IkRigValidateContext;

// rig의 솔버 하나를 적는 하위 객체다(Docs/Design/IkRig 5.1절 — UE FIKRigSolverBase와 그 설정).
// 솔버 종류를 더하려면 상속한다.
//
//   ROCKS_CLASS()
//   class LookIkSolverDefinition final : public IkSolverDefinition {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit LookIkSolverDefinition(Allocator& allocator) noexcept
//           : IkSolverDefinition(allocator) {}
//       ROCKS_PROPERTY(Edit, Category = "Look") Name headBone;
//       Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
//       void Validate(IkRigValidateContext& context) const noexcept override;
//   };
//
//   // .cpp에서 IkRigValidateContext.h를 include한다.
//   void LookIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
//       context.NeedBone("headBone", headBone);
//   }
ROCKS_CLASS(Abstract)
class ROCKS_IKRIG_API IkSolverDefinition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit IkSolverDefinition(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 거짓이면 이 솔버를 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Solver", DisplayName = "Enabled") bool isEnabled = true;

    // 설정을 복사한, 아직 메시에 연결하지 않은 솔버를 만든다. 오류나 빈 포인터면 rig에서 이 솔버가
    // 빠진다(OutOfMemory면 rig 만들기가 실패한다).
    virtual Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept = 0;

    // 잘못 적은 칸을 context에 알린다. 켜진 솔버만 부른다.
    virtual void Validate(IkRigValidateContext& context) const noexcept = 0;
};

} // namespace rocks
