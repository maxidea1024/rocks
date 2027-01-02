#include <IkRig/IkRigValidateContext.h>
#include <IkRigTestFixtures/TestTwoGoalIkSolverDefinition.h>

namespace rocks::ik_rig_fixture {

Result<UniquePtr<IkSolver>>
TestTwoGoalIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    (void)allocator;
    return Result<UniquePtr<IkSolver>>::Success(UniquePtr<IkSolver>());
}

void TestTwoGoalIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("bone", bone);
    context.NeedGoal("aimGoal", aimGoal);
    context.NeedGoal("poleGoal", poleGoal);
}

IkSolverLinks TestTwoGoalIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("bone"),
        IkSolverLink::Goal("aimGoal"),
        IkSolverLink::Goal("poleGoal"),
    };
    return {.fields = fields};
}

} // namespace rocks::ik_rig_fixture
