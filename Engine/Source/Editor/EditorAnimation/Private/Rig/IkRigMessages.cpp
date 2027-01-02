#include "IkRigMessages.h"

#include "IkRigIssueTexts.h"
#include "IkRigSnapshot.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRigBindIssue.h>
#include <IkRig/IkRigIssue.h>
#include <IkRigTools/RigTemplateMatch.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace ik_rig_messages {

constexpr TextLiteral DetailText =
    Loc("IkRigEditor.Messages.Detail", "{Problem} ({Detail})",
        {.note = "A problem of an IK rig and the setting, bone or goal that it is about."});
constexpr TextLiteral FieldItemText = Loc("IkRigEditor.Messages.FieldItem", "{Field} {Number}",
                                          {.note = "An entry of a list setting, such as Bones 2."});
constexpr TextLiteral GoalPlaceText = Loc("IkRigEditor.Messages.GoalPlace", "Goal {Number}");
constexpr TextLiteral ChainPlaceText =
    Loc("IkRigEditor.Messages.ChainPlace", "Retarget Chain {Number}");
constexpr TextLiteral SolverPlaceText = Loc("IkRigEditor.Messages.SolverPlace", "Solver {Number}");
constexpr TextLiteral ExcludedPlaceText =
    Loc("IkRigEditor.Messages.ExcludedPlace", "Excluded Bone {Number}");

constexpr TextLiteral UsedTemplateText = Loc(
    "IkRigEditor.Messages.UsedTemplate",
    "Used the {Template} template. {Score, number, percent} of the skeletal structure matches.");
constexpr TextLiteral MissingBoneText =
    Loc("IkRigEditor.Messages.MissingBone",
        "{Bone} was not found in this skeleton, but is used by {Template}.");
constexpr TextLiteral MovedBoneText =
    Loc("IkRigEditor.Messages.MovedBone", "{Bone} has a different parent in the template: "
                                          "{Template}.");
constexpr TextLiteral ExtendedChainText =
    Loc("IkRigEditor.Messages.ExtendedChain",
        "The {Chain} chain was expanded beyond the template by {Count, plural, one {# bone} other "
        "{# bones}}.");
constexpr TextLiteral GoalWithoutChainText = Loc(
    "IkRigEditor.Messages.GoalWithoutChain", "No retarget chain was found for the goal {Goal}.");

constexpr TextLiteral SelectGoalText = Loc("IkRigEditor.Messages.SelectGoal", "Select Goal");
constexpr TextLiteral SelectChainText =
    Loc("IkRigEditor.Messages.SelectChain", "Select Retarget Chain");
constexpr TextLiteral SelectSolverText = Loc("IkRigEditor.Messages.SelectSolver", "Select Solver");

StringView NameOf(MessageLogSeverity severity) noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        return "Error";
    case MessageLogSeverity::Warning:
        return "Warning";
    case MessageLogSeverity::Info:
        return "Info";
    }

    return {};
}

// 이름이 없거나 읽지 못하면 빈 Text다.
Text TextOf(Name name, NamePool& names) noexcept {
    if (name.IsNone()) {
        return Text();
    }

    const auto lease = names.Acquire(name);
    return lease ? Text::FromValue(lease.Value().View()) : Text();
}

Text Numbered(TextLiteral pattern, uint32 index) noexcept {
    return Text::Format(pattern, {{"Number", static_cast<uint64>(index) + 1}});
}

// detail이 있으면 괄호 안에 붙인다.
Text WithDetail(Text problem, Text detail) noexcept {
    return detail.IsEmpty()
               ? Move(problem)
               : Text::Format(DetailText, {{"Problem", Move(problem)}, {"Detail", Move(detail)}});
}

// "settings.goals"의 둘째 항목이면 "Goals 2"다. 칸이 없으면 빈 Text다.
Result<Text> FieldOf(const IkRigIssue& issue, Allocator& allocator) noexcept {
    StringView field(issue.field);
    for (usize index = field.ByteCount(); index > 0; --index) {
        if (field.Data()[index - 1] == '.') {
            field = field.SliceBytes(index, field.ByteCount() - index);
            break;
        }
    }

    if (field.IsEmpty()) {
        return Result<Text>::Success(Text());
    }

    String name(allocator);
    if (auto made = DefaultDisplayName(field, name); !made) {
        return Result<Text>::Failure(made.Error());
    }

    Text shown = Text::FromValue(name.View());
    return Result<Text>::Success(
        issue.item == IkRigIssue::None
            ? Move(shown)
            : Text::Format(FieldItemText, {{"Field", Move(shown)},
                                           {"Number", static_cast<uint64>(issue.item) + 1}}));
}

Name NameAt(Span<const Name> names, uint32 index) noexcept {
    return index < names.Size() ? names[index] : Name{};
}

// 이름이 비었으면 번호로 부른다.
Text PlaceOf(Name name, TextLiteral pattern, uint32 index, NamePool& names) noexcept {
    Text place = TextOf(name, names);
    return place.IsEmpty() ? Numbered(pattern, index) : Move(place);
}

Result<void> ResolveInto(const Text& text, const TextContextSnapshot& context,
                         String& out) noexcept {
    if (text.IsEmpty()) {
        out.Clear();
        return Result<void>::Success();
    }

    const auto shown = ResolveText(text, context);
    return shown ? out.TryAssign(shown.Value().value.View()) : Result<void>::Failure(shown.Error());
}

// index번 솔버의 객체와 이름을 적는다.
void PointAtSolver(const IkRigSnapshot& snapshot, uint32 index, IkRigMessageTarget& target,
                   Text& place) noexcept {
    const ObjectHandle object =
        index < snapshot.solverSlots.Size() ? snapshot.solverSlots[index] : ObjectHandle{};
    const IkRigSolverSnapshot* const solver =
        object.IsNull() ? nullptr : snapshot.FindSolver(object);
    if (solver == nullptr) {
        place = Numbered(SolverPlaceText, index);
        return;
    }

    target.solver = object;
    place = solver->title.Clone();
}

} // namespace ik_rig_messages

IkRigMessages::IkRigMessages(Allocator& allocator, const TextContextSnapshot& context,
                             RevealHandler&& reveal) noexcept
    : allocator_(allocator), context_(context), reveal_(Move(reveal)), lines_(allocator) {
}

Result<void> IkRigMessages::Resolve(const TextContextSnapshot& context, Line& line) noexcept {
    auto shown = ik_rig_messages::ResolveInto(line.text, context, line.shownText);
    return shown ? ik_rig_messages::ResolveInto(line.place, context, line.shownPlace) : Move(shown);
}

Result<void> IkRigMessages::SetContext(const TextContextSnapshot& context) noexcept {
    if (context.Revision() == context_.Revision()) {
        return Result<void>::Success();
    }

    Array<Line> lines(allocator_);
    for (const Line& line : lines_) {
        Line next(allocator_);
        next.severity = line.severity;
        next.target = line.target;
        next.text = line.text.Clone();
        next.place = line.place.Clone();
        auto done = Resolve(context, next);
        if (done) {
            done = lines.TryPushBack(Move(next));
        }

        if (!done) {
            return done;
        }
    }

    lines_ = Move(lines);
    context_ = context;
    ++version_;
    return Result<void>::Success();
}

Result<void> IkRigMessages::AddLine(Line&& line, Array<Line>& out) const noexcept {
    auto shown = Resolve(context_, line);
    return shown ? out.TryPushBack(Move(line)) : Move(shown);
}

Result<void> IkRigMessages::AddIssue(const IkRigIssue& issue, const IkRigSnapshot& snapshot,
                                     NamePool& names, Array<Line>& out) const noexcept {
    using namespace ik_rig_messages;
    Line line(allocator_);
    auto detail = FieldOf(issue, allocator_);
    if (!detail) {
        return Result<void>::Failure(detail.Error());
    }

    if (issue.solver != IkRigIssue::None) {
        PointAtSolver(snapshot, issue.solver, line.target, line.place);
    } else if (issue.chain != IkRigIssue::None) {
        line.target.chain = NameAt(snapshot.chains.View(), issue.chain);
        line.place = PlaceOf(line.target.chain, ChainPlaceText, issue.chain, names);
    } else if (issue.goal != IkRigIssue::None) {
        line.target.goal = NameAt(snapshot.goals.View(), issue.goal);
        line.place = PlaceOf(line.target.goal, GoalPlaceText, issue.goal, names);
    } else if (issue.item != IkRigIssue::None) {
        line.place = Numbered(ExcludedPlaceText, issue.item);
    }

    line.text = WithDetail(IkRigIssueText(issue.kind), Move(detail.Value()));
    return AddLine(Move(line), out);
}

Result<void> IkRigMessages::AddBindIssue(const IkRigBindIssue& issue, const IkRigSnapshot& snapshot,
                                         NamePool& names, usize& nextGoal,
                                         Array<Line>& out) const noexcept {
    using namespace ik_rig_messages;
    Line line(allocator_);
    Text detail = TextOf(issue.name, names);
    if (issue.solver != IkRigBindIssue::NoSolver) {
        PointAtSolver(snapshot, issue.solver, line.target, line.place);
    } else {
        // 목표의 까닭은 목표의 본을 이름으로 주고 목표의 차례를 지킨다. 그래서 같은 본의 목표가
        // 여럿이어도 저마다의 목표를 가리킨다.
        usize goal = nextGoal;
        while (goal < snapshot.goalBones.Size() && snapshot.goalBones[goal] != issue.name) {
            ++goal;
        }

        if (goal < snapshot.goals.Size()) {
            line.target.goal = snapshot.goals[goal];
            line.place = PlaceOf(line.target.goal, GoalPlaceText, static_cast<uint32>(goal), names);
            nextGoal = goal + 1;
        }
    }

    line.text = WithDetail(IkBindIssueText(issue.issue), Move(detail));
    return AddLine(Move(line), out);
}

Result<void> IkRigMessages::ShowIssues(Span<const IkRigIssue> issues,
                                       Span<const IkRigBindIssue> bindIssues,
                                       const IkRigSnapshot& snapshot, NamePool& names) noexcept {
    Array<Line> lines(allocator_);
    for (const IkRigIssue& issue : issues) {
        if (auto added = AddIssue(issue, snapshot, names, lines); !added) {
            return added;
        }
    }

    usize nextGoal = 0;
    for (const IkRigBindIssue& issue : bindIssues) {
        if (issue.issue == IkBindIssue::None) {
            continue;
        }

        if (auto added = AddBindIssue(issue, snapshot, names, nextGoal, lines); !added) {
            return added;
        }
    }

    return ReplaceIssues(Move(lines));
}

Result<void> IkRigMessages::ShowTemplate(const RigTemplateMatch& match, NamePool& names) noexcept {
    using namespace ik_rig_messages;
    Array<Line> lines(allocator_);
    Result<void> added = Result<void>::Success();
    const auto add = [&](MessageLogSeverity severity, Text text, Name chain) noexcept {
        if (added) {
            Line line(allocator_);
            line.severity = severity;
            line.target.chain = chain;
            line.place = TextOf(chain, names);
            line.text = Move(text);
            added = AddLine(Move(line), lines);
        }
    };
    if (match.IsFound()) {
        add(MessageLogSeverity::Info,
            Text::Format(UsedTemplateText, {{"Template", Text::FromValue(match.templateName)},
                                            {"Score", match.score}}),
            {});
    }

    for (const StringView bone : match.missingBones) {
        add(MessageLogSeverity::Warning,
            Text::Format(MissingBoneText, {{"Bone", Text::FromValue(bone)},
                                           {"Template", Text::FromValue(match.templateName)}}),
            {});
    }

    for (const Name bone : match.movedBones) {
        add(MessageLogSeverity::Warning,
            Text::Format(MovedBoneText, {{"Bone", TextOf(bone, names)},
                                         {"Template", Text::FromValue(match.templateName)}}),
            {});
    }

    for (const ExtendedRigChain& chain : match.extendedChains) {
        add(MessageLogSeverity::Warning,
            Text::Format(ExtendedChainText, {{"Chain", TextOf(chain.chain, names)},
                                             {"Count", static_cast<uint64>(chain.boneCount)}}),
            chain.chain);
    }

    return added ? ReplaceNotes(Move(lines)) : Move(added);
}

Result<void> IkRigMessages::AddGoalsWithoutChain(Span<const Name> goals, NamePool& names) noexcept {
    using namespace ik_rig_messages;
    Array<Line> lines(allocator_);
    for (const Name goal : goals) {
        Line line(allocator_);
        line.target.goal = goal;
        line.place = TextOf(goal, names);
        if (line.place.IsEmpty()) {
            continue;
        }

        line.text = Text::Format(GoalWithoutChainText, {{"Goal", line.place.Clone()}});
        if (auto added = AddLine(Move(line), lines); !added) {
            return added;
        }
    }

    if (lines.IsEmpty()) {
        return Result<void>::Success();
    }

    // 앞의 글 뒤, 잘못의 줄 앞에 넣는다.
    if (auto reserved = lines_.TryReserve(lines_.Size() + lines.Size()); !reserved) {
        return reserved;
    }

    for (Line& line : lines) {
        (void)lines_.TryInsert(Move(line), noteCount_);
        ++noteCount_;
    }

    ++version_;
    return Result<void>::Success();
}

void IkRigMessages::ClearNotes() noexcept {
    // 줄이 줄기만 해서 실패하지 않는다.
    (void)ReplaceNotes(Array<Line>(allocator_));
}

bool IkRigMessages::SameLines(Span<const Line> left, Span<const Line> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const Line& a = left[index];
        const Line& b = right[index];
        if (a.severity != b.severity || a.target != b.target ||
            a.shownText.View() != b.shownText.View() ||
            a.shownPlace.View() != b.shownPlace.View()) {
            return false;
        }
    }

    return true;
}

Result<void> IkRigMessages::ReplaceNotes(Array<Line>&& notes) noexcept {
    if (SameLines(notes.View(), lines_.View().Left(noteCount_))) {
        return Result<void>::Success();
    }

    const usize count = notes.Size();
    if (auto reserved = notes.TryReserve(count + IssueCount()); !reserved) {
        return reserved;
    }

    for (usize index = noteCount_; index < lines_.Size(); ++index) {
        (void)notes.TryPushBack(Move(lines_[index]));
    }

    lines_ = Move(notes);
    noteCount_ = count;
    ++version_;
    return Result<void>::Success();
}

Result<void> IkRigMessages::ReplaceIssues(Array<Line>&& issues) noexcept {
    if (SameLines(issues.View(), lines_.View().Right(IssueCount()))) {
        return Result<void>::Success();
    }

    if (auto reserved = lines_.TryReserve(noteCount_ + issues.Size()); !reserved) {
        return reserved;
    }

    if (IssueCount() != 0) {
        (void)lines_.TryRemoveAt(noteCount_, IssueCount());
    }

    for (Line& line : issues) {
        (void)lines_.TryPushBack(Move(line));
    }

    ++version_;
    return Result<void>::Success();
}

MessageLogMessageView IkRigMessages::At(usize index) const noexcept {
    const Line& line = lines_[index];
    return {.severity = line.severity,
            .text = line.shownText.View(),
            .location = {.name = line.shownPlace.View()}};
}

Result<void> IkRigMessages::AppendCopyText(usize index, StringBuilderBase& out) const noexcept {
    const Line& line = lines_[index];
    const StringView severity = ik_rig_messages::NameOf(line.severity);
    return line.shownPlace.IsEmpty()
               ? out.TryAppendFormat("{}: {}", severity, line.shownText.View())
               : out.TryAppendFormat("{}: {}: {}", severity, line.shownPlace.View(),
                                     line.shownText.View());
}

bool IkRigMessages::CanOpen(usize index) const noexcept {
    return !lines_[index].target.IsEmpty();
}

void IkRigMessages::Open(usize index) noexcept {
    // 고르는 동안 목록이 바뀔 수 있다.
    const IkRigMessageTarget target = lines_[index].target;
    if (!target.IsEmpty()) {
        reveal_.Execute(target);
    }
}

Text IkRigMessages::OpenLabel(usize index) const noexcept {
    const IkRigMessageTarget& target = lines_[index].target;
    if (!target.solver.IsNull()) {
        return Text(ik_rig_messages::SelectSolverText);
    }

    if (!target.chain.IsNone()) {
        return Text(ik_rig_messages::SelectChainText);
    }

    return target.goal.IsNone() ? Text() : Text(ik_rig_messages::SelectGoalText);
}

} // namespace rocks::editor
