#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkSolver.h>
#include <IkRig/IkSolverLinks.h>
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
//       IkSolverLinks Links() const noexcept override;
//   };
//
//   // .cpp에서 IkRigValidateContext.h를 include한다.
//   void LookIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
//       context.NeedBone("headBone", headBone);
//   }
//   IkSolverLinks LookIkSolverDefinition::Links() const noexcept {
//       static constexpr IkSolverLink fields[] = {IkSolverLink::StartBone("headBone")};
//       return {.fields = fields};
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

    // 본과 목표를 적는 칸이다. 편집기가 목표를 잇고 본을 정하는 데 쓴다. 비우면 그런 명령이 꺼지고,
    // 목표의 이름을 바꿔도 이 솔버의 칸은 따라가지 않는다. 시험은 CheckIkSolverLinks로 한다.
    virtual IkSolverLinks Links() const noexcept {
        return {};
    }
};

} // namespace rocks
