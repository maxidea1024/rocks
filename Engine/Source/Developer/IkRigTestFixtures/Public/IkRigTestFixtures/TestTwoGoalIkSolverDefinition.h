#pragma once

#include <Core/Text/Name.h>
#include <IkRig/IkSolverDefinition.h>
#include <Meta/Annotations.h>

namespace rocks::ik_rig_fixture {

// 목표의 칸이 둘인 솔버다. 아무것도 움직이지 않는다. 편집 함수가 칸을 고르는 차례를 시험한다.
ROCKS_CLASS()
class ROCKS_IKRIGTESTFIXTURES_API TestTwoGoalIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTwoGoalIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Aim") Name bone;
    ROCKS_PROPERTY(Edit, Category = "Aim") Name aimGoal;
    ROCKS_PROPERTY(Edit, Category = "Aim") Name poleGoal;
};

} // namespace rocks::ik_rig_fixture
