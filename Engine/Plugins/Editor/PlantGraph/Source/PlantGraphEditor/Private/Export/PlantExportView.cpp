#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantExportView.h"

#include "../PlantGraphEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral ExportedOneText =
    Loc("PlantGraphEditor.Export.ExportedOne", "Exported {Path}");
constexpr TextLiteral ExportedManyText =
    Loc("PlantGraphEditor.Export.ExportedMany", "Exported {Count} assets");
constexpr TextLiteral ExportStoppedText =
    Loc("PlantGraphEditor.Export.Stopped", "Export stopped. Assets already written: {Count}");
constexpr TextLiteral ExportHasFailuresText =
    Loc("PlantGraphEditor.Export.HasFailures", "Could not export {Count} of the chosen assets");
constexpr TextLiteral ExportSeeMessagesText =
    Loc("PlantGraphEditor.Export.SeeMessages", "See the Messages tab.");
constexpr TextLiteral ExportNotOpenedText =
    Loc("PlantGraphEditor.Export.NotOpened", "The export window could not be opened");

usize CountOf(Span<const PlantExportItem> items, PlantExportState state) noexcept {
    usize count = 0;
    for (const PlantExportItem& item : items) {
        count += item.state == state ? 1 : 0;
    }

    return count;
}

Guid GraphOf(const nodegraph::GraphDocument& document, Guid node) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& candidate : graph.nodes) {
            if (candidate.id == node) {
                return graph.id;
            }
        }
    }

    return {};
}

} // namespace

PlantExportView::PlantExportView(Allocator& allocator) noexcept
    : allocator_(allocator), notes_(allocator) {
}

PlantExportView::~PlantExportView() noexcept {
    Release();
}

void PlantExportView::Connect(Args&& args) noexcept {
    args_ = Move(args);
}

bool PlantExportView::CanOpen() const noexcept {
    return args_.canvas && !NeedsFrames() && !(dialog_ && dialog_->IsOpen());
}

void PlantExportView::Open(Guid onlyNode) noexcept {
    if (!CanOpen()) {
        return;
    }

    if (auto opened = TryOpen(onlyNode); !opened) {
        Log::Error(LogPlantGraphEditor, "The plant export window could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        if (args_.notifications != nullptr) {
            ui::NotificationInfo info(allocator_);
            info.text = Text(ExportNotOpenedText);
            info.subText = Text::FromValue(ErrorCodeName(opened.Error()));
            info.defaultState = ui::NotificationCompletionState::Fail;
            (void)args_.notifications->AddShowLogLink(info);
            (void)args_.notifications->Add(Move(info));
        }
    }
}

Result<void> PlantExportView::TryOpen(Guid onlyNode) noexcept {
    // 앞의 창은 끝났다.
    if (dialog_) {
        dialog_->Release();
        dialog_.Reset();
    }

    auto dialog = SharedPtr<PlantExportDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto opened = dialog.Value()->Open(
        {.from = args_.canvas.Get(),
         .shaper = args_.shaper,
         .assets = args_.assets,
         .session = args_.session,
         .scheduler = args_.scheduler,
         .graph = args_.graph,
         .onlyNode = onlyNode},
        PlantExportDialog::WrittenCallback::CreateLambda(
            [this](Span<const PlantExportItem> items, bool isCancelled) noexcept {
                HandleWritten(items, isCancelled);
            }));
    if (opened) {
        dialog_ = Move(dialog.Value());
    }

    return opened;
}

void PlantExportView::Update() noexcept {
    if (dialog_) {
        dialog_->Update();
    }
}

void PlantExportView::Interrupt() noexcept {
    if (dialog_) {
        dialog_->Interrupt();
    }
}

void PlantExportView::Release() noexcept {
    if (dialog_) {
        dialog_->Release();
        dialog_.Reset();
    }

    args_ = {};
}

void PlantExportView::ClearNotes() noexcept {
    if (!notes_.items.IsEmpty()) {
        notes_.items.Clear();
        ++notesRevision_;
    }
}

void PlantExportView::HandleWritten(Span<const PlantExportItem> items, bool isCancelled) noexcept {
    ClearNotes();
    const Result<void> kept = KeepNotes(items, isCancelled);
    ++notesRevision_;
    if (!kept) {
        Log::Warning(LogPlantGraphEditor,
                     "The problems of the plant export could not be listed ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    Notify(items, isCancelled);
}

Result<void> PlantExportView::KeepNotes(Span<const PlantExportItem> items,
                                        bool isCancelled) noexcept {
    auto read = args_.canvas->Model()->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphDocument& document = read.Value().Document();
    for (const PlantExportItem& item : items) {
        const Guid graph = GraphOf(document, item.node);
        // 취소해서 하지 못한 것에는 까닭이 없다.
        if (item.state == PlantExportState::Failed && !(isCancelled && item.problem.IsEmpty())) {
            if (auto added =
                    notes_.Add(nodegraph::GraphDiagnosticSeverity::Error, 0, item.graph.value,
                               graph, item.node, Name(), item.problem.View());
                !added) {
                return added;
            }
        }

        if (item.state == PlantExportState::NotChosen) {
            continue;
        }

        for (const String& warning : item.warnings) {
            if (auto added = notes_.Add(nodegraph::GraphDiagnosticSeverity::Warning, 0,
                                        item.graph.value, graph, item.node, Name(), warning.View());
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void PlantExportView::Notify(Span<const PlantExportItem> items, bool isCancelled) noexcept {
    if (args_.notifications == nullptr) {
        return;
    }

    const usize written = CountOf(items, PlantExportState::Written);
    const usize failed = CountOf(items, PlantExportState::Failed);
    ui::NotificationInfo info(allocator_);
    if (isCancelled) {
        if (written == 0) {
            return;
        }

        info.text = Text::Format(Text(ExportStoppedText),
                                 {{"Count", Text::Integer(static_cast<int64>(written))}});
    } else if (failed != 0) {
        info.text = Text::Format(Text(ExportHasFailuresText),
                                 {{"Count", Text::Integer(static_cast<int64>(failed))}});
        info.subText = Text(ExportSeeMessagesText);
        info.defaultState = ui::NotificationCompletionState::Fail;
    } else if (written == 1) {
        for (const PlantExportItem& item : items) {
            if (item.state == PlantExportState::Written) {
                info.text = Text::Format(
                    Text(ExportedOneText),
                    {{"Path", Text::FromValue(item.IsBarkSheet() ? item.sheetPath.View()
                                                                 : item.meshPath.View())}});
            }
        }

        info.defaultState = ui::NotificationCompletionState::Success;
    } else {
        info.text = Text::Format(Text(ExportedManyText),
                                 {{"Count", Text::Integer(static_cast<int64>(written))}});
        info.defaultState = ui::NotificationCompletionState::Success;
    }

    (void)args_.notifications->Add(Move(info));
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
