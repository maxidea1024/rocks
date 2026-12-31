#include <TextureGraphTools/TextureGraphProblem.h>

// 계산할 수 없는 까닭의 문구다(Docs/Design/TextureGraph.ko.md 6.3절).
namespace rocks::texturegraph {

StringView TextureGraphProblemMessage(TextureGraphProblemKind kind) noexcept {
    switch (kind) {
    case TextureGraphProblemKind::None:
        return StringView();
    case TextureGraphProblemKind::BadDocument:
        return "The document is not a texture graph";
    case TextureGraphProblemKind::BadCollapsedNode:
        return "A collapsed node could not be opened";
    case TextureGraphProblemKind::UnknownNode:
        return "The graph has a node of an unknown type";
    case TextureGraphProblemKind::Cycle:
        return "The connections form a loop";
    case TextureGraphProblemKind::BadPinValue:
        return "The value of an input could not be read";
    case TextureGraphProblemKind::NeedsSingleValue:
        return "An input that needs a single value is connected to an image";
    case TextureGraphProblemKind::NotConnectable:
        return "An input that only takes a setting is connected";
    case TextureGraphProblemKind::MissingPin:
        return "A connection starts from an output that does not exist";
    case TextureGraphProblemKind::TextureNotLoaded:
        return "The texture of a Texture node could not be read";
    case TextureGraphProblemKind::MaterialNotLoaded:
        return "The material of a node could not be drawn";
    case TextureGraphProblemKind::MaterialNotReady:
        return "The material of a node is being prepared";
    case TextureGraphProblemKind::GraphNotLoaded:
        return "The graph of a Texture Graph node could not be read";
    case TextureGraphProblemKind::GraphCallsItself:
        return "A graph uses itself through its Texture Graph nodes";
    case TextureGraphProblemKind::TooManyNodes:
        return "The graph and the graphs that it uses have too many nodes";
    case TextureGraphProblemKind::BadOutputName:
        return "An output name must have only letters, digits and underscores";
    case TextureGraphProblemKind::DuplicateOutputName:
        return "Two outputs have the same name";
    }

    return StringView();
}

} // namespace rocks::texturegraph
