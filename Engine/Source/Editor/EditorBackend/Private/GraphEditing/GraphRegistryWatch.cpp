#include "GraphRegistryWatch.h"

#include <EditorBackend/GraphEditing/GraphEditing.h>

namespace rocks::editor::detail {

void GraphRegistryWatch::OnNodeTypesChanged(Span<const nodegraph::NodeTypeKey> keys) noexcept {
    owner_.OnNodeTypesChanged(registry_, keys);
}

} // namespace rocks::editor::detail
