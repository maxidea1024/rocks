#include <GraphView/GraphCommentAction.h>

namespace rocks::editor {

namespace {

// 항목 글(GraphActionEntry)은 StringView라 번역 문구를 담지 못한다. 등록 노드 이름과 같은 원문이다.
constexpr StringView NewCommentAction = "New Comment";
constexpr StringView SelectionCommentAction = "Create Comment from Selection";
constexpr StringView NewCommentActionKeywords = "comment box group";
constexpr StringView NewCommentActionToolTip = "Creates a comment box.";
constexpr StringView SelectionCommentActionToolTip =
    "Creates a comment box around the selected nodes.";

} // namespace

nodegraph::GraphActionEntry MakeCommentAction(bool wrapsSelection) noexcept {
    nodegraph::GraphActionEntry entry;
    entry.kind = nodegraph::GraphActionKind::Comment;
    entry.displayName = wrapsSelection ? SelectionCommentAction : NewCommentAction;
    entry.keywords = NewCommentActionKeywords;
    entry.tooltip = wrapsSelection ? SelectionCommentActionToolTip : NewCommentActionToolTip;
    return entry;
}

} // namespace rocks::editor
