#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkRigValidateContext.h>

namespace rocks {

IkRigValidateContext::IkRigValidateContext(Span<const IkRigGoal> goals, uint32 solver,
                                           Span<bool> usedGoals, Array<IkRigIssue>* out) noexcept
    : goals_(goals), usedGoals_(usedGoals), out_(out), solver_(solver) {
    ROCKS_ASSERT(usedGoals.Size() == goals.Size());
}

void IkRigValidateContext::Add(IkRigIssue::Kind kind, const IkRigFieldPath& field) noexcept {
    if (out_ == nullptr) {
        return;
    }

    IkRigIssue issue;
    issue.kind = kind;
    issue.solver = solver_;
    issue.item = field.item;
    issue.field = field.field;
    issue.itemField = field.itemField;
    if (auto added = out_->TryPushBack(issue); !added) {
        error_ = added.Error();
    }
}

void IkRigValidateContext::NeedBone(const IkRigFieldPath& field, Name bone) noexcept {
    if (bone == Name{}) {
        Add(IkRigIssue::Kind::MissingBone, field);
    }
}

void IkRigValidateContext::NeedGoal(const IkRigFieldPath& field, Name goal) noexcept {
    if (goal == Name{}) {
        Add(IkRigIssue::Kind::MissingGoal, field);
        return;
    }

    bool isKnown = false;
    for (usize index = 0; index < goals_.Size(); ++index) {
        if (goals_[index].name == goal) {
            usedGoals_[index] = true;
            isKnown = true;
        }
    }

    if (!isKnown) {
        Add(IkRigIssue::Kind::UnknownGoal, field);
    }
}

void IkRigValidateContext::NeedAxis(const IkRigFieldPath& field, IkAxis axis) noexcept {
    if (axis == IkAxis::None) {
        Add(IkRigIssue::Kind::MissingAxis, field);
    }
}

void IkRigValidateContext::NeedFinite(const IkRigFieldPath& field, double value) noexcept {
    if (!math::IsFinite(value)) {
        Add(IkRigIssue::Kind::InvalidSetting, field);
    }
}

void IkRigValidateContext::NeedFinite(const IkRigFieldPath& field, const Vec3& value) noexcept {
    if (!value.IsFinite()) {
        Add(IkRigIssue::Kind::InvalidSetting, field);
    }
}

void IkRigValidateContext::NeedItems(const IkRigFieldPath& field, usize count) noexcept {
    if (count == 0) {
        Add(IkRigIssue::Kind::EmptyList, field);
    }
}

Result<void> IkRigValidateContext::Finish() const noexcept {
    return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
}

} // namespace rocks
