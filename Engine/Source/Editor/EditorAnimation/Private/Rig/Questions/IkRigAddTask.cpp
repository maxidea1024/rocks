#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigAddTask.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigEdits.h"
#include "../IkRigMesh.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRigTools/RigChainBones.h>
#include <IkRigTools/RigChainGuess.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_add_task {

constexpr TextLiteral FailedText =
    Loc("IkRigEditor.Add.Failed", "The new element could not be added ({Error})");
constexpr TextLiteral NoMirrorText = Loc(
    "IkRigEditor.Add.NoMirror", "No bones were found on the other side of the selected chains.");
constexpr TextLiteral NotLinkedText =
    Loc("IkRigEditor.Add.NotLinked",
        "The new goal was not connected to a solver that can use only one goal.");
constexpr StringView GoalSuffix = "_Goal";
constexpr StringView DefaultChainName = "NewRetargetChain";
// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float NoticeSeconds = 5.0f;

} // namespace ik_rig_add_task

IkRigAddTask::IkRigAddTask(Allocator& allocator) noexcept
    : allocator_(allocator), goals_(allocator), chains_(allocator), question_(allocator) {
}

Result<void> IkRigAddTask::Start(StartArgs&& args) noexcept {
    if (args.state == nullptr || args.edits == nullptr || !args.findAnchor.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ready = question_.Start(args.shaper, args.platform);
    if (ready) {
        args_ = Move(args);
    }

    return ready;
}

void IkRigAddTask::Release() noexcept {
    question_.Cancel();
    Clear();
    args_ = {};
}

void IkRigAddTask::Clear() noexcept {
    goals_.Clear();
    chains_.Clear();
    index_ = 0;
    newSolver_ = {};
    isMirror_ = false;
}

bool IkRigAddTask::CanStart() const noexcept {
    return args_.state != nullptr && args_.state->CanEdit() && !IsAsking();
}

void IkRigAddTask::Notify(Text&& text) const noexcept {
    args_.notify.ExecuteIfBound(IkRigNotice{
        .text = Move(text), .isFailure = true, .seconds = ik_rig_add_task::NoticeSeconds});
}

void IkRigAddTask::Fail(const Result<void>& done) noexcept {
    const StringView error = ErrorCodeName(done.Error());
    Log::Warning(LogEditorAnimation, "A new IK rig element could not be added ({Error})", error);
    Notify(ik_rig_add_task::FailedText.Format({{"Error", Text::FromValue(error)}}));
    Clear();
}

Text IkRigAddTask::TextOf(Name name) const noexcept {
    return ReadNameText(*args_.state->Args().packages, name);
}

Name IkRigAddTask::GoalOfBone(Name bone) const noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    const usize index = bone.IsNone() ? rig.goals.Size() : rig.goalBones.Find(bone);
    return index < rig.goals.Size() ? rig.goals[index] : Name{};
}

// ---- 솔버 물음 ----

bool IkRigAddTask::NeedsSolver() const noexcept {
    return args_.state->Snapshot().solvers.IsEmpty() && newSolver_ == TypeId{};
}

IkRigQuestion::Answer IkRigAddTask::Then(Step step) noexcept {
    return IkRigQuestion::Answer::CreateLambda(
        [this, step](int32 button) noexcept { (this->*step)(button); });
}

void IkRigAddTask::AskSolver(Step step) noexcept {
    const ui::Element* const anchor = args_.findAnchor.Execute();
    const auto asked =
        anchor != nullptr
            ? question_.AskSolver(*anchor, args_.state->Args().packages->Registry().Types(),
                                  Then(step))
            : Result<void>::Failure(ErrorCode::NotReady);
    if (!asked) {
        Fail(asked);
    }
}

void IkRigAddTask::SelectAddedSolver() noexcept {
    if (newSolver_ == TypeId{}) {
        return;
    }

    const auto solvers = args_.edits->Solvers();
    if (!solvers || solvers.Value().IsEmpty()) {
        return;
    }

    // 새 솔버는 목록의 끝에 있다.
    const ObjectHandle added = solvers.Value().Last();
    if (auto picked = args_.state->Selection().SetSolvers({&added, 1}); !picked) {
        Log::Warning(LogEditorAnimation, "The new IK solver could not be selected ({Error})",
                     ErrorCodeName(picked.Error()));
    }
}

// ---- 목표 ----

void IkRigAddTask::AddGoals() noexcept {
    if (!CanStart()) {
        return;
    }

    Clear();
    if (auto collected = CollectGoals(); !collected) {
        Fail(collected);
        return;
    }

    if (goals_.IsEmpty()) {
        return;
    }

    if (NeedsSolver()) {
        AskSolver(&IkRigAddTask::HandleGoalSolver);
    } else {
        AskNextGoal();
    }
}

Result<void> IkRigAddTask::CollectGoals() noexcept {
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind != IkRigItemKind::Bone) {
            continue;
        }

        GoalDraft goal(allocator_);
        goal.bone = item.name;
        Result<void> named = goal.name.TryAssign(TextOf(item.name).SourcePattern());
        named = named ? goal.name.TryAppend(ik_rig_add_task::GoalSuffix) : Move(named);
        named = named ? goals_.TryPushBack(Move(goal)) : Move(named);
        if (!named) {
            return named;
        }
    }

    return Result<void>::Success();
}

void IkRigAddTask::HandleGoalSolver(int32 button) noexcept {
    if (button < 0) {
        // 창을 닫으면 모두 그만둔다.
        Clear();
        return;
    }

    if (button == IkRigAddSolverButton) {
        newSolver_ = question_.PickedSolver();
    }

    AskNextGoal();
}

void IkRigAddTask::AskNextGoal() noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    for (; index_ < goals_.Size(); ++index_) {
        const GoalDraft& goal = goals_[index_];
        // 끝 본이 이 본이고 목표가 빈 사슬이다.
        usize chain = 0;
        while (chain < rig.chains.Size() &&
               !(rig.chainEndBones[chain] == goal.bone && rig.chainGoals[chain].IsNone())) {
            ++chain;
        }

        if (chain == rig.chains.Size()) {
            continue;
        }

        const ui::Element* const anchor = args_.findAnchor.Execute();
        const auto asked = anchor != nullptr
                               ? question_.AskAssignGoal(*anchor, Text::FromValue(goal.name.View()),
                                                         TextOf(rig.chains[chain]),
                                                         Then(&IkRigAddTask::HandleAssign))
                               : Result<void>::Failure(ErrorCode::NotReady);
        if (!asked) {
            Fail(asked);
            return;
        }

        goals_[index_].chain = rig.chains[chain];
        return;
    }

    // 실패는 편집이 알린다.
    (void)CommitGoals();
    Clear();
}

void IkRigAddTask::HandleAssign(int32 button) noexcept {
    if (button != IkRigAssignGoalButton) {
        goals_[index_].chain = {};
    }

    ++index_;
    AskNextGoal();
}

Result<void> IkRigAddTask::CommitGoals() noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    Array<IkRigGoalRequest> requests(allocator_);
    for (const GoalDraft& goal : goals_) {
        // 묻는 동안 사슬이 없어졌을 수 있다.
        const Name chain = rig.chains.Contains(goal.chain) ? goal.chain : Name{};
        if (auto added =
                requests.TryPushBack({.name = goal.name.View(), .bone = goal.bone, .chain = chain});
            !added) {
            return added;
        }
    }

    Array<Name> made(allocator_);
    IkRigSelection& selection = args_.state->Selection();
    if (auto added = args_.edits->AddGoals(
            requests.View(), {.solvers = selection.Solvers(), .newSolver = newSolver_}, made);
        !added) {
        return added;
    }

    SelectAddedSolver();
    const IkRigItem last{.kind = IkRigItemKind::Goal, .name = made.Last()};
    return selection.SetItems({&last, 1});
}

// ---- 사슬 ----

void IkRigAddTask::AddChains() noexcept {
    if (!CanStart() || !args_.state->Mesh()) {
        return;
    }

    Clear();
    if (auto collected = CollectChains(); !collected) {
        Fail(collected);
        return;
    }

    AskNextChain();
}

Result<void> IkRigAddTask::AddChainDraft(Name name, Name start, Name end, Name goalLike) noexcept {
    ChainDraft chain(allocator_);
    chain.start = start;
    chain.end = end;
    chain.goal = GoalOfBone(end);
    chain.goalLike = goalLike;
    auto named = chain.name.TryAssign(name.IsNone() ? ik_rig_add_task::DefaultChainName
                                                    : TextOf(name).SourcePattern());
    return named ? chains_.TryPushBack(Move(chain)) : Move(named);
}

Result<void> IkRigAddTask::CollectChains() noexcept {
    const IkHierarchy& hierarchy = args_.state->Mesh()->Hierarchy();
    Array<uint32> bones(allocator_);
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        const int32 bone = item.kind == IkRigItemKind::Bone ? hierarchy.FindBone(item.name) : -1;
        if (bone >= 0) {
            if (auto added = bones.TryPushBack(static_cast<uint32>(bone)); !added) {
                return added;
            }
        }
    }

    Array<RigChainBones> found(allocator_);
    if (auto read = FindRigChains(hierarchy, bones.View(), found); !read) {
        return read;
    }

    if (found.IsEmpty()) {
        return AddChainDraft({}, {}, {}, {});
    }

    NamePool& names = *args_.state->Args().packages->Registry().Names();
    for (const RigChainBones& chain : found) {
        const auto name = GuessRigChainName(hierarchy, chain, names);
        auto added = name ? AddChainDraft(name.Value(), hierarchy.BoneName(chain.start),
                                          hierarchy.BoneName(chain.end), {})
                          : Result<void>::Failure(name.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void IkRigAddTask::AskNextChain() noexcept {
    if (index_ == chains_.Size()) {
        // 실패는 편집이 알린다.
        (void)CommitChains();
        Clear();
        return;
    }

    const ChainDraft& chain = chains_[index_];
    const ui::Element* const anchor = args_.findAnchor.Execute();
    const auto asked = anchor != nullptr ? question_.AskChain(*anchor,
                                                              {.name = chain.name.View(),
                                                               .startBone = TextOf(chain.start),
                                                               .endBone = TextOf(chain.end),
                                                               .goal = TextOf(chain.goal),
                                                               .canAddGoal = !chain.end.IsNone()},
                                                              Then(&IkRigAddTask::HandleChain))
                                         : Result<void>::Failure(ErrorCode::NotReady);
    if (!asked) {
        Fail(asked);
    }
}

void IkRigAddTask::HandleChain(int32 button) noexcept {
    ChainDraft& chain = chains_[index_];
    chain.isAccepted = button == IkRigAddChainButton || button == IkRigAddChainWithGoalButton;
    if (!chain.isAccepted) {
        // 이 사슬만 뺀다.
        ++index_;
        AskNextChain();
        return;
    }

    if (auto named = chain.name.TryAssign(question_.ChainName()); !named) {
        Fail(named);
        return;
    }

    if (button == IkRigAddChainButton) {
        chain.goal = {};
    } else {
        chain.addsGoal = chain.goal.IsNone();
    }

    if (chain.addsGoal && NeedsSolver()) {
        AskSolver(&IkRigAddTask::HandleChainSolver);
        return;
    }

    ++index_;
    AskNextChain();
}

void IkRigAddTask::HandleChainSolver(int32 button) noexcept {
    // 창을 닫으면 목표만 만들지 않는다(UE).
    chains_[index_].addsGoal = button >= 0;
    if (button == IkRigAddSolverButton) {
        newSolver_ = question_.PickedSolver();
    }

    ++index_;
    AskNextChain();
}

Result<void> IkRigAddTask::CommitChains() noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    Array<IkRigChainRequest> requests(allocator_);
    for (const ChainDraft& chain : chains_) {
        if (!chain.isAccepted) {
            continue;
        }

        // 묻는 동안 목표가 없어졌을 수 있다.
        const Name goal = rig.goals.Contains(chain.goal) ? chain.goal : Name{};
        const Name goalLike = rig.goals.Contains(chain.goalLike) ? chain.goalLike : Name{};

        if (auto added = requests.TryPushBack({.name = chain.name.View(),
                                               .startBone = chain.start,
                                               .endBone = chain.end,
                                               .goal = goal,
                                               .addsGoal = chain.addsGoal,
                                               .goalLike = goalLike});
            !added) {
            return added;
        }
    }

    if (requests.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Name> made(allocator_);
    if (auto added = args_.edits->AddChains(
            requests.View(),
            {.solvers = args_.state->Selection().Solvers(), .newSolver = newSolver_}, made,
            isMirror_);
        !added) {
        return added;
    }

    SelectAddedSolver();
    NotifyUnlinked();
    return Result<void>::Success();
}

// ---- 반대쪽 사슬 ----

void IkRigAddTask::MirrorChains(Span<const Name> chains) noexcept {
    if (!CanStart() || !args_.state->Mesh() || chains.IsEmpty()) {
        return;
    }

    Clear();
    isMirror_ = true;
    if (auto collected = CollectMirrors(chains); !collected) {
        Fail(collected);
        return;
    }

    if (chains_.IsEmpty()) {
        Notify(Text(ik_rig_add_task::NoMirrorText));
        return;
    }

    AskNextChain();
}

Result<void> IkRigAddTask::CollectMirrors(Span<const Name> chains) noexcept {
    const IkRigSnapshot& rig = args_.state->Snapshot();
    const IkHierarchy& hierarchy = args_.state->Mesh()->Hierarchy();
    NamePool& names = *args_.state->Args().packages->Registry().Names();
    for (const Name name : chains) {
        const usize index = rig.chains.Find(name);
        if (index >= rig.chains.Size()) {
            continue;
        }

        const int32 start = hierarchy.FindBone(rig.chainStartBones[index]);
        const int32 end = hierarchy.FindBone(rig.chainEndBones[index]);
        if (start < 0 || end < 0 ||
            !hierarchy.IsAncestorOrSelf(static_cast<uint32>(start), static_cast<uint32>(end))) {
            continue;
        }

        RigChainBones mirrored;
        const auto found = MirrorRigChain(
            hierarchy, {.start = static_cast<uint32>(start), .end = static_cast<uint32>(end)},
            names, allocator_, mirrored);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        // 이름에 왼쪽과 오른쪽이 없으면 찾은 본에서 짓는다.
        auto mirroredName = MirrorRigName(name, names, allocator_);
        if (mirroredName && mirroredName.Value().IsNone()) {
            mirroredName = GuessRigChainName(hierarchy, mirrored, names);
        }

        auto added = mirroredName
                         ? AddChainDraft(mirroredName.Value(), hierarchy.BoneName(mirrored.start),
                                         hierarchy.BoneName(mirrored.end),
                                         GoalOfBone(rig.chainEndBones[index]))
                         : Result<void>::Failure(mirroredName.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void IkRigAddTask::NotifyUnlinked() const noexcept {
    for (const ChainDraft& chain : chains_) {
        if (!chain.isAccepted || !chain.addsGoal || chain.goalLike.IsNone()) {
            continue;
        }

        for (const IkRigSolverSnapshot& solver : args_.state->Snapshot().solvers) {
            if (!solver.takesManyGoals && solver.goals.Contains(chain.goalLike)) {
                Notify(Text(ik_rig_add_task::NotLinkedText));
                return;
            }
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
