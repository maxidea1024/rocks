#include "RetargetNames.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetarget/RetargetValidateContext.h>

namespace rocks {

namespace {

using RetargetIssueKind = PoseRetargetIssue::Kind;

// 칸의 경로가 넉넉히 들어가는 크기다. 예: settings.chains[13].foot.vertical.
constexpr usize FieldPathBytes = 96;

} // namespace

void RetargetValidateContext::NeedBone(const RetargetFieldPath& field, Name bone) noexcept {
    if (bone == Name{}) {
        Add(RetargetIssueKind::MissingBone, field);
    }
}

void RetargetValidateContext::NeedChain(const RetargetFieldPath& field, Name chain) noexcept {
    RetargetIssueKind kind{};
    if (FindChainIssue(chain, kind)) {
        Add(kind, field);
    }
}

void RetargetValidateContext::NeedPose(const RetargetFieldPath& field, Name pose) noexcept {
    if (!retarget_detail::HasName(input_.poses, pose)) {
        Add(RetargetIssueKind::UnknownPose, field);
    }
}

void RetargetValidateContext::Add(PoseRetargetIssue::Kind kind,
                                  const RetargetFieldPath& field) noexcept {
    StringBuilder<FieldPathBytes> path(input_.out.GetAllocator());
    path.Append(field.field);
    if (field.item != RetargetFieldPath::NoItem) {
        path.AppendFormat("[{}]", field.item);
    }

    if (!field.itemField.IsEmpty()) {
        path.AppendFormat(".{}", field.itemField);
    }

    AddIssue(kind, path);
}

void RetargetValidateContext::NeedRig(const RetargetFieldPath& field, ObjectHandle rig) noexcept {
    if (rig.IsNull()) {
        Add(RetargetIssueKind::MissingRig, field);
    } else if (!input_.assets.Resolve<IkRig>(input_.access, rig)) {
        Add(RetargetIssueKind::UnreadableRig, field);
    }
}

Result<void> RetargetValidateContext::Finish() const noexcept {
    return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
}

bool RetargetValidateContext::FindChainIssue(Name chain,
                                             PoseRetargetIssue::Kind& kind) const noexcept {
    kind = chain == Name{} ? RetargetIssueKind::MissingChain : RetargetIssueKind::UnknownChain;
    return chain == Name{} || (input_.hasChains && !retarget_detail::HasName(input_.chains, chain));
}

void RetargetValidateContext::AddWrong(const Link& at, bool isRight) noexcept {
    if (!isRight) {
        AddIssue(RetargetIssueKind::InvalidSetting, at);
    }
}

void RetargetValidateContext::CheckChain(const Link& at, Name chain, bool isRepeated) noexcept {
    RetargetIssueKind kind{};
    if (FindChainIssue(chain, kind)) {
        AddIssue(kind, at);
    } else if (isRepeated) {
        AddIssue(RetargetIssueKind::RepeatedChain, at);
    }
}

void RetargetValidateContext::AddIssue(PoseRetargetIssue::Kind kind, const Link& at) noexcept {
    StringBuilder<FieldPathBytes> path(input_.out.GetAllocator());
    AppendLink(at, path);
    AddIssue(kind, path);
}

void RetargetValidateContext::AppendLink(const Link& link, StringBuilderBase& out) noexcept {
    if (link.parent != nullptr) {
        AppendLink(*link.parent, out);
    }

    if (link.field.IsEmpty()) {
        out.AppendFormat("[{}]", link.item);
    } else {
        out.AppendFormat("{}{}", link.parent != nullptr ? "." : "", link.field);
    }
}

void RetargetValidateContext::AddIssue(PoseRetargetIssue::Kind kind,
                                       const StringBuilderBase& path) noexcept {
    if (auto written = path.Status(); !written) {
        error_ = written.Error();
        return;
    }

    PoseRetargetIssue issue(input_.out.GetAllocator());
    issue.kind = kind;
    issue.step = input_.step;
    issue.goalStep = input_.goalStep;
    if (auto copied = issue.path.TryAssign(path.View()); !copied) {
        error_ = copied.Error();
        return;
    }

    if (auto added = input_.out.TryPushBack(Move(issue)); !added) {
        error_ = added.Error();
    }
}

} // namespace rocks
