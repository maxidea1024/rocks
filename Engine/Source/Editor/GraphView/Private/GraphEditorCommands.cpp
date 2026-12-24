#include "GraphEditorCommandText.h"

#include <GraphView/GraphEditorCommands.h>
#include <Localization/Loc.h>

// 그래프 편집기 명령 정의다(Docs/Design/NodeGraph 11.4.8절 GD-V71, 11.4.9절 GD-V81).
namespace rocks::editor {

namespace {

// 그래프 편집기 명령 셋 문구다(UE 문맥 표시 이름 "Graph Editor").
constexpr TextLiteral GraphEditorCommandCategory =
    Loc("GraphView.Commands.Category", "Graph Editor");
constexpr TextLiteral GraphDeleteAndReconnectText =
    Loc("GraphView.Commands.DeleteAndReconnect", "Delete and Reconnect");
constexpr TextLiteral GraphDeleteAndReconnectToolTip =
    Loc("GraphView.Commands.DeleteAndReconnectToolTip",
        "Deletes the selected nodes and reconnects the links that ran through them");
constexpr TextLiteral GraphCreateCommentText =
    Loc("GraphView.Commands.CreateComment", "Create Comment");
constexpr TextLiteral GraphCreateCommentToolTip =
    Loc("GraphView.Commands.CreateCommentToolTip",
        "Creates a comment box, around the selection when there is one");

} // namespace

Result<void> DefineGraphEditorCommands(ui::CommandSet& set) noexcept {
    if (set.Find(GraphDeleteAndReconnectCommand) == nullptr) {
        if (auto added = set.Add(GraphDeleteAndReconnectCommand, GraphDeleteAndReconnectText,
                                 GraphDeleteAndReconnectToolTip,
                                 {.primary = {.key = input::Key::Delete, .shift = true},
                                  .secondary = {.key = input::Key::Backspace, .shift = true}},
                                 GraphEditorCommandCategory);
            !added) {
            return added;
        }
    }

    if (set.Find(GraphCreateCommentCommand) == nullptr) {
        if (auto added = set.Add(
                GraphCreateCommentCommand, GraphCreateCommentText, GraphCreateCommentToolTip,
                {.primary = {.key = input::Key::C}, .secondary = {}}, GraphEditorCommandCategory);
            !added) {
            return added;
        }
    }

    for (const GraphEditorCommandRow& row : GraphArrangeCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        ui::CommandChords chords;
        if (row.key != input::Key::None) {
            chords.primary = {.key = row.key, .shift = row.shift, .alt = row.alt};
        }

        if (auto added =
                set.Add(row.id, row.label, row.toolTip, chords, GraphEditorCommandCategory);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
