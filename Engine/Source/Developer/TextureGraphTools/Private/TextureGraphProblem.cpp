#include <TextureGraphTools/TextureGraphProblem.h>

// 계산할 수 없는 까닭의 문구다(Docs/Design/TextureGraph.ko.md 6.3절).
namespace rocks::texturegraph {

namespace {

// 로그에만 쓰인다. 화면은 까닭이 있을 때만 문구를 보인다.
constexpr TextLiteral NoProblemText = Invariant("None");
constexpr TextLiteral BadDocumentText =
    Loc("TextureGraph.Problem.BadDocument", "The document is not a texture graph");
constexpr TextLiteral BadCollapsedNodeText =
    Loc("TextureGraph.Problem.BadCollapsedNode", "A collapsed node could not be opened");
constexpr TextLiteral UnknownNodeText =
    Loc("TextureGraph.Problem.UnknownNode", "The graph has a node of an unknown type");
constexpr TextLiteral CycleText = Loc("TextureGraph.Problem.Cycle", "The connections form a loop");
constexpr TextLiteral BadPinValueText =
    Loc("TextureGraph.Problem.BadPinValue", "The value of an input could not be read");
constexpr TextLiteral NeedsSingleValueText =
    Loc("TextureGraph.Problem.NeedsSingleValue",
        "An input that needs a single value is connected to an image");
constexpr TextLiteral NotConnectableText =
    Loc("TextureGraph.Problem.NotConnectable", "An input that only takes a setting is connected");
constexpr TextLiteral MissingPinText = Loc(
    "TextureGraph.Problem.MissingPin", "A connection starts from an output that does not exist");
constexpr TextLiteral TextureNotLoadedText =
    Loc("TextureGraph.Problem.TextureNotLoaded", "The texture of a Texture node could not be read");
constexpr TextLiteral MaterialNotLoadedText =
    Loc("TextureGraph.Problem.MaterialNotLoaded", "The material of a node could not be drawn");
constexpr TextLiteral MaterialNotReadyText =
    Loc("TextureGraph.Problem.MaterialNotReady", "The material of a node is being prepared");
constexpr TextLiteral GraphNotLoadedText = Loc(
    "TextureGraph.Problem.GraphNotLoaded", "The graph of a Texture Graph node could not be read");
constexpr TextLiteral GraphCallsItselfText = Loc(
    "TextureGraph.Problem.GraphCallsItself", "A graph uses itself through its Texture Graph nodes");
constexpr TextLiteral TooManyNodesText =
    Loc("TextureGraph.Problem.TooManyNodes",
        "The graph and the graphs that it uses have too many nodes");
constexpr TextLiteral BadOutputNameText =
    Loc("TextureGraph.Problem.BadOutputName",
        "An output name must have only letters, digits and underscores");
constexpr TextLiteral DuplicateOutputNameText =
    Loc("TextureGraph.Problem.DuplicateOutputName", "Two outputs have the same name");

} // namespace

TextLiteral TextureGraphProblemText(TextureGraphProblemKind kind) noexcept {
    switch (kind) {
    case TextureGraphProblemKind::None:
        return NoProblemText;
    case TextureGraphProblemKind::BadDocument:
        return BadDocumentText;
    case TextureGraphProblemKind::BadCollapsedNode:
        return BadCollapsedNodeText;
    case TextureGraphProblemKind::UnknownNode:
        return UnknownNodeText;
    case TextureGraphProblemKind::Cycle:
        return CycleText;
    case TextureGraphProblemKind::BadPinValue:
        return BadPinValueText;
    case TextureGraphProblemKind::NeedsSingleValue:
        return NeedsSingleValueText;
    case TextureGraphProblemKind::NotConnectable:
        return NotConnectableText;
    case TextureGraphProblemKind::MissingPin:
        return MissingPinText;
    case TextureGraphProblemKind::TextureNotLoaded:
        return TextureNotLoadedText;
    case TextureGraphProblemKind::MaterialNotLoaded:
        return MaterialNotLoadedText;
    case TextureGraphProblemKind::MaterialNotReady:
        return MaterialNotReadyText;
    case TextureGraphProblemKind::GraphNotLoaded:
        return GraphNotLoadedText;
    case TextureGraphProblemKind::GraphCallsItself:
        return GraphCallsItselfText;
    case TextureGraphProblemKind::TooManyNodes:
        return TooManyNodesText;
    case TextureGraphProblemKind::BadOutputName:
        return BadOutputNameText;
    case TextureGraphProblemKind::DuplicateOutputName:
        return DuplicateOutputNameText;
    }

    return NoProblemText;
}

} // namespace rocks::texturegraph
