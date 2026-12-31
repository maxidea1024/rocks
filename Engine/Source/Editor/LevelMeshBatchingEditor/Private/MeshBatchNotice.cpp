#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchNotice.h"

#include "MeshBatchSummary.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 묶기 결과의 알림 글이다(Docs/Design/RocksStrata 58.4절).
namespace rocks::editor {

namespace {

constexpr TextLiteral CreatedText =
    Loc("LevelMeshBatchingEditor.Notice.Created", "Created the mesh batch {Name}");
constexpr TextLiteral UpdatedOneText =
    Loc("LevelMeshBatchingEditor.Notice.UpdatedOne", "1 mesh batch updated");
constexpr TextLiteral UpdatedText =
    Loc("LevelMeshBatchingEditor.Notice.Updated", "{Count} mesh batches updated");
constexpr TextLiteral UpToDateText =
    Loc("LevelMeshBatchingEditor.Notice.UpToDate", "The mesh batches are already up to date");
constexpr TextLiteral NoneText =
    Loc("LevelMeshBatchingEditor.Notice.None", "There are no mesh batches to update");
constexpr TextLiteral CancelledText =
    Loc("LevelMeshBatchingEditor.Notice.Cancelled", "The mesh batch update was cancelled");
constexpr TextLiteral LeftOutOneText =
    Loc("LevelMeshBatchingEditor.Notice.LeftOutOne", "1 mesh component was left out");
constexpr TextLiteral LeftOutText =
    Loc("LevelMeshBatchingEditor.Notice.LeftOut", "{Count} mesh components were left out");
constexpr TextLiteral FailedOneText =
    Loc("LevelMeshBatchingEditor.Notice.FailedOne", "{Name} could not be batched");
constexpr TextLiteral FailedUnnamedText =
    Loc("LevelMeshBatchingEditor.Notice.FailedUnnamed", "The mesh batch could not be made");
constexpr TextLiteral FailedText =
    Loc("LevelMeshBatchingEditor.Notice.Failed", "{Count} mesh batches could not be made");
constexpr TextLiteral FirstFailureText =
    Loc("LevelMeshBatchingEditor.Notice.FirstFailure", "{Name}: {Reason}");
constexpr TextLiteral NothingToBatchText =
    Loc("LevelMeshBatchingEditor.Notice.NothingToBatch",
        "The level has no static meshes that can be batched");
constexpr TextLiteral BusyText =
    Loc("LevelMeshBatchingEditor.Notice.Busy", "It has unsaved changes or is being written");
constexpr TextLiteral TakenText =
    Loc("LevelMeshBatchingEditor.Notice.Taken", "An asset with this name already exists");
constexpr TextLiteral ReasonWithDiagnosticText =
    Loc("LevelMeshBatchingEditor.Notice.ReasonWithDiagnostic", "{Error}: {Diagnostic}");

// 첫 실패의 까닭이다. 사용자가 바로 고칠 수 있는 것은 풀어 쓴다.
Text ReasonOf(const MeshBatchSummary& summary) noexcept {
    if (summary.firstHasNothingToBatch) {
        return Text(NothingToBatchText);
    }

    if (summary.firstError == ErrorCode::Busy) {
        return Text(BusyText);
    }

    if (summary.firstError == ErrorCode::AlreadyExists) {
        return Text(TakenText);
    }

    Text error = Text::FromValue(ErrorCodeName(summary.firstError));
    if (summary.firstDiagnostic == AssetDiagnosticCode::None) {
        return error;
    }

    return Text::Format(
        ReasonWithDiagnosticText,
        {{"Error", error},
         {"Diagnostic", Text::FromValue(AssetDiagnosticName(summary.firstDiagnostic))}});
}

Text CountedText(uint32 count, const TextLiteral& one, const TextLiteral& many) noexcept {
    return count == 1 ? Text(one) : Text::Format(many, {{"Count", static_cast<uint64>(count)}});
}

void FillFailure(const MeshBatchSummary& summary, ui::NotificationInfo& info) noexcept {
    info.defaultState = ui::NotificationCompletionState::Fail;
    if (summary.failed == 1) {
        info.text = summary.firstFailure.IsEmpty()
                        ? Text(FailedUnnamedText)
                        : Text::Format(FailedOneText,
                                       {{"Name", Text::FromValue(summary.firstFailure.View())}});
        info.subText = ReasonOf(summary);
        return;
    }

    info.text = CountedText(summary.failed, FailedText, FailedText);
    info.subText =
        Text::Format(FirstFailureText, {{"Name", Text::FromValue(summary.firstFailure.View())},
                                        {"Reason", ReasonOf(summary)}});
}

} // namespace

ui::NotificationInfo MakeMeshBatchNotice(Allocator& allocator,
                                         const MeshBatchSummary& summary) noexcept {
    ui::NotificationInfo info(allocator);
    if (summary.failed > 0) {
        FillFailure(summary, info);
        return info;
    }

    if (summary.cancelled) {
        info.text = Text(CancelledText);
        if (summary.updated > 0) {
            info.subText = CountedText(summary.updated, UpdatedOneText, UpdatedText);
        }

        return info;
    }

    info.defaultState = ui::NotificationCompletionState::Success;
    if (!summary.created.IsEmpty()) {
        info.text = Text::Format(CreatedText, {{"Name", Text::FromValue(summary.created.View())}});
    } else if (summary.updated > 0) {
        info.text = CountedText(summary.updated, UpdatedOneText, UpdatedText);
    } else {
        info.text = Text(summary.upToDate > 0 ? UpToDateText : NoneText);
    }

    if (summary.leftOut > 0) {
        info.subText = CountedText(summary.leftOut, LeftOutOneText, LeftOutText);
    }

    return info;
}

bool IsMeshBatchLogWorthReading(const MeshBatchSummary& summary) noexcept {
    return summary.failed > 0 || summary.leftOut > 0;
}

void ShowMeshBatchNotice(EditorNotifications& notifications, Allocator& allocator,
                         const MeshBatchSummary& summary) noexcept {
    ui::NotificationInfo info = MakeMeshBatchNotice(allocator, summary);
    if (IsMeshBatchLogWorthReading(summary)) {
        (void)notifications.AddShowLogLink(info);
    }

    (void)notifications.Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
