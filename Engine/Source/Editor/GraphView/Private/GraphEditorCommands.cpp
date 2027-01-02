#include "GraphEditorCommandText.h"

#include <GraphView/GraphEditorCommands.h>
#include <Localization/Loc.h>

// 그래프 편집기 명령 정의다(Docs/Design/NodeGraph 11.4.8절 GD-V71, 11.4.9절 GD-V81, 11.4.14절
// GD-V120).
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
constexpr TextLiteral GraphGoToParentText =
    Loc("GraphView.Commands.GoToParent", "Go to Parent Graph");
constexpr TextLiteral GraphGoToParentToolTip =
    Loc("GraphView.Commands.GoToParentToolTip", "Opens the graph that contains this graph");
constexpr TextLiteral GraphGoToChildText = Loc("GraphView.Commands.GoToChild", "Go to Child Graph");
constexpr TextLiteral GraphGoToChildToolTip =
    Loc("GraphView.Commands.GoToChildToolTip", "Lists the graphs inside this graph and opens one");
constexpr TextLiteral GraphQuickJumpText =
    Loc("GraphView.Commands.QuickJump", "Quick Jump {Number}");
constexpr TextLiteral GraphQuickJumpToolTip =
    Loc("GraphView.Commands.QuickJumpToolTip", "Goes to the location and zoom saved as {Number}");
constexpr TextLiteral GraphSetQuickJumpText =
    Loc("GraphView.Commands.SetQuickJump", "Set Quick Jump {Number}");
constexpr TextLiteral GraphSetQuickJumpToolTip =
    Loc("GraphView.Commands.SetQuickJumpToolTip",
        "Saves the current location and zoom of the graph as quick jump {Number}");
constexpr TextLiteral GraphClearQuickJumpText =
    Loc("GraphView.Commands.ClearQuickJump", "Clear Quick Jump {Number}");
constexpr TextLiteral GraphClearQuickJumpToolTip =
    Loc("GraphView.Commands.ClearQuickJumpToolTip",
        "Clears the location and zoom saved as quick jump {Number}");
constexpr TextLiteral GraphClearAllQuickJumpsText =
    Loc("GraphView.Commands.ClearAllQuickJumps", "Clear All Quick Jumps");
constexpr TextLiteral GraphClearAllQuickJumpsToolTip =
    Loc("GraphView.Commands.ClearAllQuickJumpsToolTip", "Clears every quick jump of the graph");

// 보기 북마크 번호의 숫자 키다.
constexpr input::Key GraphQuickJumpKeys[] = {
    input::Key::Digit0, input::Key::Digit1, input::Key::Digit2, input::Key::Digit3,
    input::Key::Digit4, input::Key::Digit5, input::Key::Digit6, input::Key::Digit7,
    input::Key::Digit8, input::Key::Digit9};
static_assert(sizeof(GraphQuickJumpKeys) / sizeof(GraphQuickJumpKeys[0]) == GraphQuickJumpCount);

// 이미 있는 명령은 그대로 둔다.
Result<void> DefineQuickJumpCommand(ui::CommandSet& set, Guid id, const Text& label,
                                    const Text& toolTip, ui::KeyChord chord) noexcept {
    return set.Find(id) != nullptr
               ? Result<void>::Success()
               : set.Add(id, label, toolTip, {.primary = chord, .secondary = {}},
                         GraphEditorCommandCategory);
}

Result<void> DefineQuickJumpCommands(ui::CommandSet& set) noexcept {
    for (uint32 number = 0; number < GraphQuickJumpCount; ++number) {
        const auto numbered = [number](TextLiteral text) noexcept {
            return Text::Format(Text(text), {{"Number", number}});
        };
        const input::Key key = GraphQuickJumpKeys[number];
        auto defined =
            DefineQuickJumpCommand(set, GraphQuickJumpCommand(number), numbered(GraphQuickJumpText),
                                   numbered(GraphQuickJumpToolTip), {.key = key, .shift = true});
        if (defined) {
            defined = DefineQuickJumpCommand(
                set, GraphSetQuickJumpCommand(number), numbered(GraphSetQuickJumpText),
                numbered(GraphSetQuickJumpToolTip), {.key = key, .control = true});
        }

        if (defined) {
            defined = DefineQuickJumpCommand(set, GraphClearQuickJumpCommand(number),
                                             numbered(GraphClearQuickJumpText),
                                             numbered(GraphClearQuickJumpToolTip), {});
        }

        if (!defined) {
            return defined;
        }
    }

    return DefineQuickJumpCommand(set, GraphClearAllQuickJumpsCommand,
                                  Text(GraphClearAllQuickJumpsText),
                                  Text(GraphClearAllQuickJumpsToolTip), {});
}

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

    for (const GraphEditorCommandRow& row : GraphFoldCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(row.id, row.label, row.toolTip, {}, GraphEditorCommandCategory);
            !added) {
            return added;
        }
    }

    const struct {
        Guid id;
        TextLiteral label;
        TextLiteral toolTip;
        input::Key key;
    } navigation[] = {
        {GraphGoToParentCommand, GraphGoToParentText, GraphGoToParentToolTip, input::Key::PageUp},
        {GraphGoToChildCommand, GraphGoToChildText, GraphGoToChildToolTip, input::Key::PageDown}};
    for (const auto& row : navigation) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added =
                set.Add(row.id, row.label, row.toolTip,
                        {.primary = {.key = row.key}, .secondary = {}}, GraphEditorCommandCategory);
            !added) {
            return added;
        }
    }

    return DefineQuickJumpCommands(set);
}

} // namespace rocks::editor
