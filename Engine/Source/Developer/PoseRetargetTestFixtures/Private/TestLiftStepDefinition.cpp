#include <Core/Move.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetStepWork.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetargetTestFixtures/TestLiftSettings.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>

namespace rocks::pose_retarget_fixture {

namespace {

class TestLiftStep final : public RetargetStep {
public:
    TestLiftStep(Name bone, float height) noexcept : name_(bone), height_(height) {
    }

    static Result<UniquePtr<RetargetStep>> Make(Name bone, float height,
                                                Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<RetargetStep>>;
        auto made = UniquePtr<TestLiftStep>::TryMake(allocator, bone, height);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(name_, height_, allocator);
    }

    Result<bool> Bind(RetargetBindContext& context) noexcept override {
        bone_ = context.FindBone(name_, RetargetSide::Target);
        return Result<bool>::Success(bone_ >= 0);
    }

    bool Run(RetargetFrame& frame, RetargetStepWork&) const noexcept override {
        const uint32 bone = static_cast<uint32>(bone_);
        if (!frame.target.IsEvaluated(bone)) {
            return true;
        }

        Transform3d lifted = frame.target.Component(bone);
        lifted.translation.z += static_cast<double>(height_);
        return frame.target.MoveBone(bone, lifted);
    }

private:
    Name name_;
    float height_ = 0.0f;
    int32 bone_ = -1;
};

} // namespace

Result<UniquePtr<RetargetStep>>
TestLiftStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    switch (creation) {
    case TestStepCreation::Works:
        return TestLiftStep::Make(bone, height, context.GetAllocator());
    case TestStepCreation::Fails:
        return Result<UniquePtr<RetargetStep>>::Failure(ErrorCode::Unsupported);
    case TestStepCreation::GivesNothing:
        break;
    }

    return Result<UniquePtr<RetargetStep>>::Success(UniquePtr<RetargetStep>());
}

void TestLiftStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.NeedBone("bone", bone);
    context.Check("height", height);
    context.Check("settings", settings);
    if (settings.sourceChain != Name{}) {
        context.NeedChain("settings.sourceChain", settings.sourceChain, RetargetSide::Source);
    }

    if (settings.needsPose) {
        context.NeedPose("settings.poseName", settings.poseName);
    }

    if (!settings.note.IsEmpty()) {
        context.AddProblem("settings.note", settings.note.View());
    }
}

Result<void> TestLiftStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    edit.Chain(settings.sourceChain, RetargetSide::Source);
    return Result<void>::Success();
}

} // namespace rocks::pose_retarget_fixture
