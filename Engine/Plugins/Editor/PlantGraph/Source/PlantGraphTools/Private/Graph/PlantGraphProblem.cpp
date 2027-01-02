#include <PlantGraphTools/Graph/PlantGraphProblem.h>

// 계산할 수 없는 까닭의 문구다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

StringView PlantGraphProblemMessage(PlantGraphProblemKind kind) noexcept {
    switch (kind) {
    case PlantGraphProblemKind::None:
        return StringView();
    case PlantGraphProblemKind::BadDocument:
        return "The document is not a plant graph";
    case PlantGraphProblemKind::CollapsedDisabled:
        return "The collapsed node is turned off";
    case PlantGraphProblemKind::CollapsedManyEdges:
        return "An input of the collapsed node has more than one connection";
    case PlantGraphProblemKind::CollapsedTooDeep:
        return "Collapsed nodes are nested too deeply";
    case PlantGraphProblemKind::NoOutput:
        return "The node has nothing to show";
    case PlantGraphProblemKind::UnknownNode:
        return "The graph has a node of an unknown type";
    case PlantGraphProblemKind::Cycle:
        return "The connections form a loop";
    case PlantGraphProblemKind::BadConnection:
        return "A connection does not fit the input";
    case PlantGraphProblemKind::MissingInput:
        return "An input is not connected";
    case PlantGraphProblemKind::ManyConnections:
        return "An input that takes one connection has more than one";
    case PlantGraphProblemKind::SamePlace:
        return "Two settings nodes set the same part of the plant";
    case PlantGraphProblemKind::BadSettings:
        return "The settings of the node could not be read";
    case PlantGraphProblemKind::MeshLoading:
        return "A mesh of the node is still loading";
    case PlantGraphProblemKind::BadMesh:
        return "A mesh of the node could not be read";
    case PlantGraphProblemKind::MeshTooLarge:
        return "The meshes of the node have too many triangles";
    case PlantGraphProblemKind::NeedsGrowth:
        return "The node needs a plant that was grown from seeds";
    case PlantGraphProblemKind::TooLarge:
        return "The plant has too many points, branches, leaves, or vertices";
    case PlantGraphProblemKind::BrokenResult:
        return "The node produced a broken plant";
    case PlantGraphProblemKind::FewerSeeds:
        return "Some seeds did not fit with this spacing";
    case PlantGraphProblemKind::EmptyPalette:
        return "The palette has nothing to place";
    case PlantGraphProblemKind::BadSurface:
        return "A plant profile or height map of the node could not be read";
    case PlantGraphProblemKind::SrgbHeights:
        return "The height map has sRGB turned on, but heights are read as they are stored";
    case PlantGraphProblemKind::BarkNoStrips:
        return "The bark sheet has no strips";
    case PlantGraphProblemKind::BarkEmptyStrip:
        return "A strip of the bark sheet has no textures";
    case PlantGraphProblemKind::BarkRepeatedChannel:
        return "A strip of the bark sheet has two textures for the same channel";
    case PlantGraphProblemKind::BarkUnnamedChannel:
        return "A custom channel of the bark sheet has no name";
    case PlantGraphProblemKind::BarkTooNarrow:
        return "A strip of the bark sheet is too narrow for its texture";
    case PlantGraphProblemKind::BarkTooWide:
        return "The strips do not fit in the bark sheet; lower their Width";
    case PlantGraphProblemKind::BarkMixedShapes:
        return "The textures of a strip have different shapes, so some of them are stretched";
    case PlantGraphProblemKind::MissingBarkSheet:
        return "The node uses a bark sheet, but none is connected";
    case PlantGraphProblemKind::MissingBarkStrip:
        return "A material uses the bark sheet, but the sheet has no strip for it";
    case PlantGraphProblemKind::BadParameter:
        return "A parameter could not be set on the node";
    case PlantGraphProblemKind::ParameterTypeChanged:
        return "The type of a parameter changed in the graph, so its value here is not used";
    case PlantGraphProblemKind::ParameterOutOfRange:
        return "A parameter is outside its range and was limited to it";
    case PlantGraphProblemKind::BadSubgraph:
        return "The plant graph of the Subgraph node could not be read";
    case PlantGraphProblemKind::SubgraphCycle:
        return "The graph uses itself through a Subgraph node";
    case PlantGraphProblemKind::SubgraphTooDeep:
        return "Subgraph nodes are nested too deeply";
    case PlantGraphProblemKind::StaleSubgraph:
        return "The pins of the plant graph changed; open and save the graph that uses it";
    case PlantGraphProblemKind::CollapsedGraphPin:
        return "The plant graph has a Graph Input or Graph Output inside a collapsed node";
    }

    return StringView();
}

StringView PlantGraphProblemCounts(PlantGraphProblemKind kind) noexcept {
    switch (kind) {
    case PlantGraphProblemKind::BadSurface:
    case PlantGraphProblemKind::SrgbHeights:
    case PlantGraphProblemKind::BarkEmptyStrip:
    case PlantGraphProblemKind::BarkRepeatedChannel:
    case PlantGraphProblemKind::BarkUnnamedChannel:
    case PlantGraphProblemKind::BarkTooNarrow:
    case PlantGraphProblemKind::BarkTooWide:
    case PlantGraphProblemKind::BarkMixedShapes:
        return "strip";
    case PlantGraphProblemKind::MissingBarkStrip:
        return "material";
    default:
        return StringView();
    }
}

PlantGraphProblemKind ProblemOfPlantBark(PlantBarkFault fault) noexcept {
    switch (fault) {
    case PlantBarkFault::EmptyStrip:
        return PlantGraphProblemKind::BarkEmptyStrip;
    case PlantBarkFault::RepeatedChannel:
        return PlantGraphProblemKind::BarkRepeatedChannel;
    case PlantBarkFault::UnnamedChannel:
        return PlantGraphProblemKind::BarkUnnamedChannel;
    case PlantBarkFault::TooNarrow:
        return PlantGraphProblemKind::BarkTooNarrow;
    case PlantBarkFault::TooWide:
        return PlantGraphProblemKind::BarkTooWide;
    case PlantBarkFault::NoStrips:
        return PlantGraphProblemKind::BarkNoStrips;
    case PlantBarkFault::None:
        break;
    }

    return PlantGraphProblemKind::None;
}

} // namespace rocks::plant
