#include <Core/Move.h>
#include <IkRig/IkRigValidateContext.h>
#include <IkRig/IkSolver.h>
#include <IkRigTestFixtures/TestLiftIkSolverDefinition.h>

namespace rocks::ik_rig_fixture {

namespace {

class TestLiftIkSolver final : public IkSolver {
public:
    TestLiftIkSolver(Name bone, float height) noexcept : name_(bone), height_(height) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override {
        report = {};
        bone_ = context.hierarchy.FindBone(name_);
        if (bone_ < 0) {
            report = {IkBindIssue::MissingBone, name_};
        }

        return Result<bool>::Success(bone_ >= 0);
    }

    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override {
        return UniquePtr<IkSolverWork>::TryMake(allocator);
    }

    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(name_, height_, allocator);
    }

    IkSolveOutcome Solve(const IkSolveInput&, IkPose& pose, IkSolverWork&) const noexcept override {
        const uint32 bone = static_cast<uint32>(bone_);
        if (!pose.IsEvaluated(bone)) {
            return IkSolveOutcome::Unchanged;
        }

        Transform3d lifted = pose.Component(bone);
        lifted.translation.z += static_cast<double>(height_);
        return pose.MoveBone(bone, lifted) ? IkSolveOutcome::Changed : IkSolveOutcome::Rejected;
    }

    static Result<UniquePtr<IkSolver>> Make(Name bone, float height,
                                            Allocator& allocator) noexcept {
        auto made = UniquePtr<TestLiftIkSolver>::TryMake(allocator, bone, height);
        return made ? Result<UniquePtr<IkSolver>>::Success(Move(made.Value()))
                    : Result<UniquePtr<IkSolver>>::Failure(made.Error());
    }

private:
    Name name_;
    float height_ = 0.0f;
    int32 bone_ = -1;
};

} // namespace

Result<UniquePtr<IkSolver>>
TestLiftIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    switch (creation) {
    case TestIkCreation::Works:
        return TestLiftIkSolver::Make(bone, height, allocator);
    case TestIkCreation::Fails:
        return Result<UniquePtr<IkSolver>>::Failure(ErrorCode::Unsupported);
    case TestIkCreation::GivesNothing:
        break;
    }

    return Result<UniquePtr<IkSolver>>::Success(UniquePtr<IkSolver>());
}

void TestLiftIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("bone", bone);
    context.NeedFinite("height", height);
}

IkSolverLinks TestLiftIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {IkSolverLink::StartBone("bone")};
    return {.fields = fields};
}

} // namespace rocks::ik_rig_fixture
