#include "StaticMeshViewTexts.h"

namespace rocks::editor {

Text StaticMeshLayerName(StaticMeshLayer layer) noexcept {
    switch (layer) {
    case StaticMeshLayer::Sockets:
        return Text(StaticMeshSocketsText);
    case StaticMeshLayer::SimpleCollision:
        return Text(StaticMeshSimpleCollisionText);
    case StaticMeshLayer::ComplexCollision:
        return Text(StaticMeshComplexCollisionText);
    case StaticMeshLayer::SelectedEdges:
        return Text(Loc("StaticMeshEditor.Views.SelectedEdges", "Selected Edges"));
    case StaticMeshLayer::Normals:
        return Text(StaticMeshNormalsText);
    case StaticMeshLayer::Tangents:
        return Text(StaticMeshTangentsText);
    case StaticMeshLayer::Binormals:
        return Text(StaticMeshBinormalsText);
    case StaticMeshLayer::Vertices:
        return Text(StaticMeshVerticesText);
    case StaticMeshLayer::UvEdges:
        break;
    }

    return Text(Loc("StaticMeshEditor.Views.Uv", "UV"));
}

} // namespace rocks::editor
