#include <IkRig/IkRigValidateContext.h>

namespace rocks {

void IkRigValidateContext::Add(IkRigIssue::Kind kind, const char* field, uint32 item) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    IkRigIssue issue;
    issue.kind = kind;
    issue.solver = solver_;
    issue.item = item;
    issue.field = field;
    if (auto added = out_.TryPushBack(issue); !added) {
        error_ = added.Error();
    }
}

void IkRigValidateContext::NeedBone(const char* field, Name bone, uint32 item) noexcept {
    if (bone == Name{}) {
        Add(IkRigIssue::Kind::MissingBone, field, item);
    }
}

void IkRigValidateContext::NeedGoal(const char* field, Name goal, uint32 item) noexcept {
    if (goal == Name{}) {
        Add(IkRigIssue::Kind::MissingGoal, field, item);
        return;
    }

    for (const IkRigGoal& known : goals_) {
        if (known.name == goal) {
            return;
        }
    }

    Add(IkRigIssue::Kind::UnknownGoal, field, item);
}

void IkRigValidateContext::NeedFinite(const char* field, bool isFinite, uint32 item) noexcept {
    if (!isFinite) {
        Add(IkRigIssue::Kind::InvalidSetting, field, item);
    }
}

void IkRigValidateContext::NeedItems(const char* field, usize count) noexcept {
    if (count == 0) {
        Add(IkRigIssue::Kind::EmptyList, field, IkRigIssue::None);
    }
}

Result<void> IkRigValidateContext::Finish() const noexcept {
    return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
}

} // namespace rocks
