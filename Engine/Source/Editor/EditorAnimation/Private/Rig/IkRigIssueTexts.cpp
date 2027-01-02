#include "IkRigIssueTexts.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace ik_rig_issue_texts {

constexpr TextLiteral EmptyGoalNameText =
    Loc("IkRigEditor.Issue.EmptyGoalName", "The goal has no name.");
constexpr TextLiteral RepeatedGoalNameText =
    Loc("IkRigEditor.Issue.RepeatedGoalName", "An earlier goal has the same name.");
constexpr TextLiteral EmptyGoalBoneText =
    Loc("IkRigEditor.Issue.EmptyGoalBone", "The goal is not assigned to a bone.");
constexpr TextLiteral EmptySolverText =
    Loc("IkRigEditor.Issue.EmptySolver", "The solver entry is empty.");
constexpr TextLiteral UnreadableSolverText =
    Loc("IkRigEditor.Issue.UnreadableSolver", "The solver cannot be read.");
constexpr TextLiteral EmptyExcludedBoneText =
    Loc("IkRigEditor.Issue.EmptyExcludedBone", "An excluded bone has no name.");
constexpr TextLiteral UnusedGoalText =
    Loc("IkRigEditor.Issue.UnusedGoal", "The goal is not connected to any solver.");
constexpr TextLiteral EmptyChainNameText =
    Loc("IkRigEditor.Issue.EmptyChainName", "The retarget chain has no name.");
constexpr TextLiteral RepeatedChainNameText =
    Loc("IkRigEditor.Issue.RepeatedChainName", "An earlier retarget chain has the same name.");
constexpr TextLiteral EmptyChainBoneText =
    Loc("IkRigEditor.Issue.EmptyChainBone", "The retarget chain needs a start and an end bone.");
constexpr TextLiteral UnknownChainGoalText =
    Loc("IkRigEditor.Issue.UnknownChainGoal", "The goal of the retarget chain does not exist.");
constexpr TextLiteral SharedChainGoalText = Loc(
    "IkRigEditor.Issue.SharedChainGoal", "An earlier retarget chain already uses the same goal.");
constexpr TextLiteral MissingSolverBoneText =
    Loc("IkRigEditor.Issue.MissingSolverBone", "The solver needs a bone.");
constexpr TextLiteral MissingSolverGoalText =
    Loc("IkRigEditor.Issue.MissingSolverGoal", "The solver needs a goal.");
constexpr TextLiteral UnknownGoalText =
    Loc("IkRigEditor.Issue.UnknownGoal", "The goal of the solver does not exist.");
constexpr TextLiteral MissingAxisText =
    Loc("IkRigEditor.Issue.MissingAxis", "The solver needs an axis.");
constexpr TextLiteral EmptyListText =
    Loc("IkRigEditor.Issue.EmptyList", "The solver is not connected to any goal.");
constexpr TextLiteral InvalidSettingText =
    Loc("IkRigEditor.Issue.InvalidSetting", "A setting is not a finite number.");

constexpr TextLiteral BoneNotInMeshText =
    Loc("IkRigEditor.Bind.MissingBone", "The bone is not in the preview mesh.");
constexpr TextLiteral NotAnAncestorText =
    Loc("IkRigEditor.Bind.NotAnAncestor", "The start bone is not above the end bone.");
constexpr TextLiteral ChainTooShortText =
    Loc("IkRigEditor.Bind.ChainTooShort", "There are too few bones between the start and the end.");
constexpr TextLiteral GoalNotInRigText =
    Loc("IkRigEditor.Bind.MissingGoal", "The goal is not in the IK rig.");
constexpr TextLiteral VirtualBoneText =
    Loc("IkRigEditor.Bind.VirtualBone", "A solver cannot move a virtual bone.");
constexpr TextLiteral ExcludedBoneText =
    Loc("IkRigEditor.Bind.ExcludedBone", "The bone is excluded from the solve.");
constexpr TextLiteral BoneNotInChainText =
    Loc("IkRigEditor.Bind.BoneNotInChain", "The solver does not move the bone.");
constexpr TextLiteral GoalWithoutBoneText =
    Loc("IkRigEditor.Bind.GoalWithoutBone", "The bone of the goal is not in the preview mesh.");

constexpr TextLiteral DetailText =
    Loc("IkRigEditor.Messages.Detail", "{Problem} ({Detail})",
        {.note = "A problem of an IK rig and the setting, bone or goal that it is about."});

} // namespace ik_rig_issue_texts

Text IkRigIssueText(IkRigIssue::Kind kind) noexcept {
    using namespace ik_rig_issue_texts;
    using Kind = IkRigIssue::Kind;
    switch (kind) {
    case Kind::EmptyGoalName:
        return Text(EmptyGoalNameText);
    case Kind::RepeatedGoalName:
        return Text(RepeatedGoalNameText);
    case Kind::EmptyGoalBone:
        return Text(EmptyGoalBoneText);
    case Kind::EmptySolver:
        return Text(EmptySolverText);
    case Kind::UnreadableSolver:
        return Text(UnreadableSolverText);
    case Kind::EmptyExcludedBone:
        return Text(EmptyExcludedBoneText);
    case Kind::UnusedGoal:
        return Text(UnusedGoalText);
    case Kind::EmptyChainName:
        return Text(EmptyChainNameText);
    case Kind::RepeatedChainName:
        return Text(RepeatedChainNameText);
    case Kind::EmptyChainBone:
        return Text(EmptyChainBoneText);
    case Kind::UnknownChainGoal:
        return Text(UnknownChainGoalText);
    case Kind::SharedChainGoal:
        return Text(SharedChainGoalText);
    case Kind::MissingBone:
        return Text(MissingSolverBoneText);
    case Kind::MissingGoal:
        return Text(MissingSolverGoalText);
    case Kind::UnknownGoal:
        return Text(UnknownGoalText);
    case Kind::MissingAxis:
        return Text(MissingAxisText);
    case Kind::EmptyList:
        return Text(EmptyListText);
    case Kind::InvalidSetting:
        return Text(InvalidSettingText);
    }

    return Text();
}

Text IkBindIssueText(IkBindIssue issue) noexcept {
    using namespace ik_rig_issue_texts;
    switch (issue) {
    case IkBindIssue::None:
        return Text();
    case IkBindIssue::MissingBone:
        return Text(BoneNotInMeshText);
    case IkBindIssue::NotAnAncestor:
        return Text(NotAnAncestorText);
    case IkBindIssue::ChainTooShort:
        return Text(ChainTooShortText);
    case IkBindIssue::MissingGoal:
        return Text(GoalNotInRigText);
    case IkBindIssue::VirtualBone:
        return Text(VirtualBoneText);
    case IkBindIssue::ExcludedBone:
        return Text(ExcludedBoneText);
    case IkBindIssue::BoneNotInChain:
        return Text(BoneNotInChainText);
    case IkBindIssue::InvalidSetting:
        return Text(InvalidSettingText);
    case IkBindIssue::GoalWithoutBone:
        return Text(GoalWithoutBoneText);
    }

    return Text();
}

Text IkRigProblemText(Text&& problem, Text&& detail) noexcept {
    return detail.IsEmpty() ? Move(problem)
                            : Text::Format(ik_rig_issue_texts::DetailText,
                                           {{"Problem", Move(problem)}, {"Detail", Move(detail)}});
}

} // namespace rocks::editor
