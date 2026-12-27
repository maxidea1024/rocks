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

void RetargetValidateContext::NeedBoneOrPelvis(const RetargetFieldPath& field, Name bone,
                                               RetargetSide side) noexcept {
    if (Rig(side).isRead) {
        NeedBone(field, bone != Name{} ? bone : Rig(side).pelvisBone);
    }
}

void RetargetValidateContext::NeedBoneOrRoot(const RetargetFieldPath& field, Name bone,
                                             RetargetSide side) noexcept {
    if (Rig(side).isRead) {
        NeedBone(field, bone != Name{} ? bone : Rig(side).rootBone);
    }
}

void RetargetValidateContext::NeedChain(const RetargetFieldPath& field, Name chain,
                                        RetargetSide side) noexcept {
    RetargetIssueKind kind{};
    if (FindChainIssue(chain, side, kind)) {
        Add(kind, field);
    }
}

void RetargetValidateContext::NeedPose(const RetargetFieldPath& field, Name pose) noexcept {
    // 이름이 없는 pose는 쓸 수 없다.
    if (pose == Name{} || !retarget_detail::HasName(input_.poses, pose)) {
        Add(RetargetIssueKind::UnknownPose, field);
    }
}

void RetargetValidateContext::Add(PoseRetargetIssue::Kind kind,
                                  const RetargetFieldPath& field) noexcept {
    AddIssue(kind, field, {});
}

void RetargetValidateContext::AddProblem(const RetargetFieldPath& field,
                                         StringView message) noexcept {
    AddIssue(RetargetIssueKind::StepProblem, field, message);
}

void RetargetValidateContext::AddIssue(PoseRetargetIssue::Kind kind, const RetargetFieldPath& field,
                                       StringView message) noexcept {
    StringBuilder<FieldPathBytes> path(input_.out.GetAllocator());
    path.Append(field.field);
    if (field.item != RetargetFieldPath::NoItem) {
        path.AppendFormat("[{}]", field.item);
    }

    if (!field.itemField.IsEmpty()) {
        path.AppendFormat(".{}", field.itemField);
    }

    AddIssue(kind, path, message);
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

bool RetargetValidateContext::HasChain(Name chain, RetargetSide side) const noexcept {
    return chain != Name{} && retarget_detail::HasName(Rig(side).chains, chain);
}

bool RetargetValidateContext::FindChainIssue(Name chain, RetargetSide side,
                                             PoseRetargetIssue::Kind& kind) const noexcept {
    kind = chain == Name{} ? RetargetIssueKind::MissingChain : RetargetIssueKind::UnknownChain;
    return chain == Name{} || (Rig(side).isRead && !HasChain(chain, side));
}

void RetargetValidateContext::AddWrong(const Link& at, bool isRight) noexcept {
    if (!isRight) {
        AddIssue(RetargetIssueKind::InvalidSetting, at);
    }
}

void RetargetValidateContext::CheckChain(const Link& at, Name chain, bool isRepeated) noexcept {
    RetargetIssueKind kind{};
    if (FindChainIssue(chain, RetargetSide::Target, kind)) {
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

void RetargetValidateContext::AddIssue(PoseRetargetIssue::Kind kind, const StringBuilderBase& path,
                                       StringView message) noexcept {
    if (auto written = path.Status(); !written) {
        error_ = written.Error();
        return;
    }

    PoseRetargetIssue issue(input_.out.GetAllocator());
    issue.kind = kind;
    issue.step = input_.step;
    issue.goalStep = input_.goalStep;
    issue.profile = input_.profile;
    if (auto copied = issue.path.TryAssign(path.View()); !copied) {
        error_ = copied.Error();
        return;
    }

    if (auto copied = issue.message.TryAssign(message); !copied) {
        error_ = copied.Error();
        return;
    }

    if (auto added = input_.out.TryPushBack(Move(issue)); !added) {
        error_ = added.Error();
    }
}

} // namespace rocks
