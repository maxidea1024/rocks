#include "GraphGallerySchema.h"

#include <NodeGraph/GraphSemantic.h>

namespace rocks::editor {

namespace {

constexpr nodegraph::PinTypeInfo GalleryPinTypeInfos[GraphGalleryPinTypeCount] = {
    {.name = "Float"}, {.name = "Vector"}, {.name = "Flow"}};
const nodegraph::PinTypeTable GalleryPinTypes{
    Span<const nodegraph::PinTypeInfo>(GalleryPinTypeInfos, GraphGalleryPinTypeCount)};

} // namespace

const nodegraph::PinTypeTable& GraphGallerySchema::PinTypes() const noexcept {
    return GalleryPinTypes;
}

Result<void>
GraphGallerySchema::NormalizeSemanticNode(const nodegraph::GraphNode& node,
                                          nodegraph::SemanticNodeWriter& writer) const noexcept {
    return writer.WriteNode(node);
}

} // namespace rocks::editor
