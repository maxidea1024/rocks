#include <Core/Move.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetDrivenPlace.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetStepWork.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetargetTestFixtures/TestLiftRange.generated.h>
#include <PoseRetargetTestFixtures/TestLiftSettings.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>

namespace rocks::pose_retarget_fixture {

namespace {

// 정의에서 옮긴 값이다.
struct LiftValues {
    float height = 0.0f;
    int32 count = 1;
    Vec3 offset;
    TestLiftRange range;
};

// 정의의 여러 자리에서 모은 설정의 사본이다.
class DrivenLift final : public RetargetDrivenSettings {
public:
    DrivenLift(const LiftValues& values, Allocator& allocator) noexcept
        : RetargetDrivenSettings(allocator), first_(values), values_(values) {
    }

    const LiftValues& Values() const noexcept {
        return values_;
    }

protected:
    RetargetDrivenPlace Find(Name chain, StringView field) noexcept override {
        if (chain != Name{}) {
            return {};
        }

        const struct {
            StringView field;
            RetargetDrivenPlace place;
        } places[] = {
            {"height", RetargetDrivenPlace::Of(values_.height)},
            {"settings.count", RetargetDrivenPlace::Of(values_.count)},
            {"settings.offset.x", RetargetDrivenPlace::Of(values_.offset.x)},
            {"settings.offset.y", RetargetDrivenPlace::Of(values_.offset.y)},
            {"settings.offset.z", RetargetDrivenPlace::Of(values_.offset.z)},
        };
        for (const auto& one : places) {
            if (one.field == field) {
                return one.place;
            }
        }

        StringView owner;
        StringView path;
        return field.Split("settings.range.", owner, path)
                   ? FindRetargetDrivenPlace(values_.range, path)
                   : RetargetDrivenPlace{};
    }

    void Restore() noexcept override {
        values_ = first_;
    }

    bool Prepare() noexcept override {
        return TestLiftRange::Validate(values_.range).IsOk();
    }

private:
    LiftValues first_;
    LiftValues values_;
};

class TestLiftStep final : public RetargetStep {
public:
    TestLiftStep(Name bone, const LiftValues& values) noexcept : name_(bone), values_(values) {
    }

    static Result<UniquePtr<RetargetStep>> Make(Name bone, const LiftValues& values,
                                                Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<RetargetStep>>;
        auto made = UniquePtr<TestLiftStep>::TryMake(allocator, bone, values);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(name_, values_, allocator);
    }

    Result<bool> Bind(RetargetBindContext& context) noexcept override {
        bone_ = context.FindBone(name_, RetargetSide::Target);
        return Result<bool>::Success(bone_ >= 0);
    }

    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override {
        using Made = Result<UniquePtr<RetargetDrivenSettings>>;
        auto made = UniquePtr<DrivenLift>::TryMake(allocator, values_, allocator);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override {
        const uint32 bone = static_cast<uint32>(bone_);
        if (!frame.target.IsEvaluated(bone)) {
            return true;
        }

        const auto* const driven = static_cast<const DrivenLift*>(work.DrivenSettings());
        const LiftValues& values = driven != nullptr ? driven->Values() : values_;
        Transform3d lifted = frame.target.Component(bone);
        lifted.translation += Vec3d(values.offset);
        lifted.translation.x += static_cast<double>(values.range.minimum);
        lifted.translation.z += static_cast<double>(values.height) * values.count;
        return frame.target.MoveBone(bone, lifted);
    }

private:
    Name name_;
    LiftValues values_;
    int32 bone_ = -1;
};

} // namespace

Result<UniquePtr<RetargetStep>>
TestLiftStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    switch (creation) {
    case TestStepCreation::Works:
        return TestLiftStep::Make(bone, {height, settings.count, settings.offset, settings.range},
                                  context.GetAllocator());
    case TestStepCreation::Fails:
        return Result<UniquePtr<RetargetStep>>::Failure(ErrorCode::Unsupported);
    case TestStepCreation::GivesNothing:
        break;
    }

    return Result<UniquePtr<RetargetStep>>::Success(UniquePtr<RetargetStep>());
}

RetargetDrivenFieldList TestLiftStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"height", "settings.count", "settings.offset",
                                          "settings.range.minimum", "settings.range.maximum"};
    return {Step, {}};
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

RetargetPoseField TestLiftStepDefinition::TargetPoseField() noexcept {
    return {"settings.poseName", &settings.poseName};
}

Result<void> TestLiftStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    edit.Chain(settings.sourceChain, RetargetSide::Source);
    return Result<void>::Success();
}

} // namespace rocks::pose_retarget_fixture
