#include "MaterialPasteFragment.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>

// 붙이기 전에 조각을 고치는 부분이다(Docs/Design/MaterialEditor 15.6절).
namespace rocks::editor {

Result<void> RemoveFragmentNode(nodegraph::GraphFragment& fragment, usize index) noexcept {
    if (index >= fragment.nodes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid gone = fragment.nodes[index].node.id;
    for (Array<nodegraph::GraphEdge>* edges : {&fragment.edges, &fragment.externalEdges}) {
        for (usize edge = edges->Size(); edge-- > 0;) {
            const nodegraph::GraphEdge& link = (*edges)[edge];
            if (!(link.fromNode == gone) && !(link.toNode == gone)) {
                continue;
            }

            if (auto dropped = edges->TryRemoveAt(edge); !dropped) {
                return Result<void>::Failure(dropped.Error());
            }
        }
    }

    auto dropped = fragment.nodes.TryRemoveAt(index);
    return dropped ? Result<void>::Success() : Result<void>::Failure(dropped.Error());
}

Result<usize> MoveFragmentToDomain(const nodegraph::NodeTypeRegistry& registry, Name domain,
                                   nodegraph::GraphFragment& fragment) noexcept {
    using Out = Result<usize>;
    const Name from = fragment.domain;
    if (from == domain) {
        return Out::Success(0);
    }

    bool isFromMaterial = false;
    bool isToMaterial = false;
    for (const StringView known :
         {material::MaterialDomainName, material::MaterialFunctionDomainName}) {
        const auto name = registry.Names().TryFind(known);
        isFromMaterial = isFromMaterial || (name && name.Value() == from);
        isToMaterial = isToMaterial || (name && name.Value() == domain);
    }

    if (!isFromMaterial || !isToMaterial) {
        return Out::Success(0);
    }

    usize removed = 0;
    for (usize index = fragment.nodes.Size(); index-- > 0;) {
        const Name type = fragment.nodes[index].node.type;
        if (registry.FindNodeType(domain, type) != nullptr ||
            registry.FindNodeType(from, type) == nullptr) {
            continue;
        }

        if (auto dropped = RemoveFragmentNode(fragment, index); !dropped) {
            return Out::Failure(dropped.Error());
        }

        ++removed;
    }

    fragment.domain = domain;
    return Out::Success(removed);
}

} // namespace rocks::editor
