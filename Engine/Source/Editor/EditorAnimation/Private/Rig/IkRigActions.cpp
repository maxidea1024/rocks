#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigActions.h"

#include "../EditorAnimationLog.h"
#include "IkRigEdits.h"
#include "IkRigRequests.h"
#include "IkRigSelection.h"
#include "IkRigState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <IkRigTools/RigTemplateMatch.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace ik_rig_actions {

constexpr float ShortSeconds = 3.0f;
// 쓴 템플릿의 이름을 읽을 만큼 둔다.
constexpr float LongSeconds = 5.0f;

constexpr TextLiteral NoMeshForChainsText =
    Loc("IkRigEditor.Notice.NoMeshForChains", "No mesh to auto-characterize. Operation cancelled.");
constexpr TextLiteral TemplateText =
    Loc("IkRigEditor.Notice.Template",
        "Using {Template} template. Skeletal structure matches with {Accuracy}% accuracy.");
constexpr TextLiteral NoTemplateText =
    Loc("IkRigEditor.Notice.NoTemplate",
        "No matching skeletal template found. Characterization skipped.");
constexpr TextLiteral NoMeshForIkText =
    Loc("IkRigEditor.Notice.NoMeshForIk", "No mesh to create IK for. Auto FBIK skipped.");
constexpr TextLiteral IkReadyText =
    Loc("IkRigEditor.Notice.IkReady", "Auto FBIK Successfully Setup.");
constexpr TextLiteral UnknownSkeletonText =
    Loc("IkRigEditor.Notice.UnknownSkeleton", "Unknown skeleton type. Auto FBIK skipped.");
constexpr TextLiteral MissingChainsText =
    Loc("IkRigEditor.Notice.MissingChains",
        "Missing retarget chains. Auto FBIK did not find all expected chains. See output.");
constexpr TextLiteral MissingRootText =
    Loc("IkRigEditor.Notice.MissingRoot", "Auto FBIK setup, but root bone was missing. Please "
                                          "assign a root bone manually.");

} // namespace ik_rig_actions

void IkRigActions::Start(StartArgs&& args) noexcept {
    args_ = Move(args);
}

void IkRigActions::Release() noexcept {
    args_ = {};
}

bool IkRigActions::CanEdit() const noexcept {
    return args_.state != nullptr && args_.edits != nullptr && args_.state->CanEdit();
}

void IkRigActions::Notify(Text&& text, bool isFailure, float seconds) const noexcept {
    args_.notify.ExecuteIfBound({.text = Move(text), .isFailure = isFailure, .seconds = seconds});
}

void IkRigActions::Warn(Result<void> done) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation,
                     "The automatic setup of the IK rig could not be reported: {Error}",
                     ErrorCodeName(done.Error()));
    }
}

Result<RigTemplateMatch> IkRigActions::Match() const noexcept {
    NamePool& names = *args_.state->Args().packages->Registry().Names();
    auto match = MatchRigTemplate(args_.state->Mesh()->Hierarchy(), names, allocator_);
    if (!match) {
        Log::Warning(LogEditorAnimation,
                     "The skeleton could not be compared with templates: {Error}",
                     ErrorCodeName(match.Error()));
        return match;
    }

    // 맞는 템플릿이 없으면 앞의 글을 지운다.
    Warn(args_.state->Messages().ShowTemplate(match.Value(), names));
    return match;
}

void IkRigActions::Reset() noexcept {
    args_.resetPreview.ExecuteIfBound();
    if (CanEdit()) {
        (void)args_.edits->ResetGoalOffsets();
    }
}

bool IkRigActions::CanRemoveSelected() const noexcept {
    if (!CanEdit()) {
        return false;
    }

    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind != IkRigItemKind::Bone) {
            return true;
        }
    }

    return false;
}

void IkRigActions::RemoveSelected() noexcept {
    if (!CanRemoveSelected()) {
        return;
    }

    const IkRigSelection& selection = args_.state->Selection();
    const Array<Name> goals = selection.Names(IkRigItemKind::Goal);
    const Array<IkRigSettingKey> goalSettings = selection.Settings(IkRigItemKind::GoalSettings);
    const Array<IkRigSettingKey> boneSettings = selection.Settings(IkRigItemKind::BoneSettings);
    // 실패는 IkRigEdits가 알린다.
    (void)args_.edits->Remove({.goals = goals.View(),
                               .goalSettings = goalSettings.View(),
                               .boneSettings = boneSettings.View()});
}

void IkRigActions::CreateChains() noexcept {
    using namespace ik_rig_actions;
    if (!CanEdit()) {
        return;
    }

    if (!args_.state->Mesh()) {
        Notify(Text(NoMeshForChainsText), true, ShortSeconds);
        return;
    }

    const auto match = Match();
    if (!match || !match.Value().IsFound()) {
        Notify(Text(NoTemplateText), true, LongSeconds);
        return;
    }

    if (!args_.edits->ApplyAutoChains(match.Value())) {
        return;
    }

    const auto accuracy = static_cast<int64>(match.Value().score * 100.0 + 0.5);
    Notify(Text::Format(TemplateText, {{"Template", Text::FromValue(match.Value().templateName)},
                                       {"Accuracy", accuracy}}),
           false, LongSeconds);
}

void IkRigActions::CreateIk() noexcept {
    using namespace ik_rig_actions;
    if (!CanEdit()) {
        return;
    }

    if (!args_.state->Mesh()) {
        Notify(Text(NoMeshForIkText), true, ShortSeconds);
        return;
    }

    const auto match = Match();
    if (!match || !match.Value().IsFound()) {
        Notify(Text(UnknownSkeletonText), true, ShortSeconds);
        return;
    }

    IkRigAutoIkResult made(allocator_);
    if (!args_.edits->ApplyAutoIk(match.Value(), made)) {
        return;
    }

    if (!made.looseChains.IsEmpty()) {
        Warn(args_.state->Messages().AddGoalsWithoutChain(
            made.looseChains.View(), *args_.state->Args().packages->Registry().Names()));
    }

    // 사용자가 할 일이 있는 것을 먼저 알린다.
    if (!made.hasStartBone) {
        Notify(Text(MissingRootText), true, ShortSeconds);
    } else if (!made.looseChains.IsEmpty()) {
        Notify(Text(MissingChainsText), true, ShortSeconds);
    } else {
        Notify(Text(IkReadyText), false, ShortSeconds);
    }
}

void IkRigActions::ShowAsset() noexcept {
    if (args_.state != nullptr) {
        args_.state->Selection().ShowAsset();
    }
}

bool IkRigActions::IsAssetShown() const noexcept {
    return args_.state != nullptr && args_.state->Selection().Focus() == IkRigFocus::Asset;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
