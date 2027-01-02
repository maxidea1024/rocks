#include "MeshUvChannels.h"

#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMesh.h>

namespace rocks::editor {

uint32 CountRenderUvChannels(const StaticMeshRenderLod& lod) noexcept {
    uint32 channels = 0;
    for (const MeshRenderStream& stream : lod.texCoords) {
        const auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        const bool pair = format && (format.Value() == graphics::VertexFormat::Half4 ||
                                     format.Value() == graphics::VertexFormat::Float4);
        channels += pair ? 2 : 1;
    }

    return channels;
}

} // namespace rocks::editor
