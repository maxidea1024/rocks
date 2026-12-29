#include <GraphView/GraphNodeNameText.h>

#include <Localization/Loc.h>

namespace rocks::editor {

namespace graph_node_name_text {

constexpr TextLiteral EmptyName = Loc("GraphView.NodeName.Empty", "The name cannot be empty.");
constexpr TextLiteral TakenName =
    Loc("GraphView.NodeName.Taken", "Another node already uses this name.");
constexpr TextLiteral InvalidCharacter =
    Loc("GraphView.NodeName.InvalidCharacter", "The name cannot contain ''{Character}''.");
constexpr TextLiteral ReservedName = Loc("GraphView.NodeName.Reserved", "This name is reserved.");
constexpr TextLiteral LongName = Loc("GraphView.NodeName.TooLong", "The name is too long.");

} // namespace graph_node_name_text

Text NodeNameIssueText(const nodegraph::NodeNameCheck& check) noexcept {
    using namespace graph_node_name_text;
    using nodegraph::NodeNameIssue;
    switch (check.issue) {
    case NodeNameIssue::None:
        return {};
    case NodeNameIssue::Empty:
        return Text(EmptyName);
    case NodeNameIssue::Taken:
        return Text(TakenName);
    case NodeNameIssue::InvalidCharacter:
        return Text::Format(InvalidCharacter,
                            {{"Character", Text::FromValue(check.invalidCharacter)}});
    case NodeNameIssue::Reserved:
        return Text(ReservedName);
    case NodeNameIssue::TooLong:
        return Text(LongName);
    }

    return {};
}

} // namespace rocks::editor
