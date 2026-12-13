#include <GraphView/GraphEditorCommands.h>
#include <Localization/Loc.h>

// 그래프 편집기 명령 정의다(Docs/Design/NodeGraph 11.4.8절 GD-V71).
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

} // namespace

Result<void> DefineGraphEditorCommands(ui::CommandSet& set) noexcept {
    if (set.Find(GraphDeleteAndReconnectCommand) != nullptr) {
        return Result<void>::Success();
    }

    return set.Add(GraphDeleteAndReconnectCommand, GraphDeleteAndReconnectText,
                   GraphDeleteAndReconnectToolTip,
                   {.primary = {.key = input::Key::Delete, .shift = true},
                    .secondary = {.key = input::Key::Backspace, .shift = true}},
                   GraphEditorCommandCategory);
}

} // namespace rocks::editor
