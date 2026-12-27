#include "Nodes/MaterialNodeTitles.h"

#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialNodeTitleQuery.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

// 머티리얼 노드의 제목이다(Docs/Design/MaterialEditor 13.6절 — UE
// UMaterialGraphNode::GetNodeTitle).
namespace rocks::material {

namespace {

// 읽지 못한 속성은 번역이 진단한다. 제목은 종류 이름이다.
Result<void> KeepMenuTitle(ErrorCode error, nodegraph::GraphNodeTitle& out) noexcept {
    out.Clear();
    return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error) : Result<void>::Success();
}

} // namespace

Result<void> MaterialGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                                    const nodegraph::GraphNode& node,
                                                    Allocator& allocator,
                                                    nodegraph::GraphNodeTitle& out) const noexcept {
    out.Clear();
    const MaterialNodeDefinition* definition = catalog_.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const bool parameter = HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter);
    const MaterialNodeTitleFn title = definition->title != nullptr ? definition->title
                                      : parameter                  ? &detail::ParameterTitle
                                                                   : nullptr;
    if (title == nullptr) {
        return Result<void>::Success();
    }

    auto properties = nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                                          definition->propertiesSchema());
    if (!properties) {
        return KeepMenuTitle(properties.Error(), out);
    }

    const MaterialNodeTitleQuery query{.view = view,
                                       .properties = properties.Value(),
                                       .menuName = definition->menu.displayName,
                                       .allocator = allocator};
    auto described = title(query, out);
    return described ? Result<void>::Success() : KeepMenuTitle(described.Error(), out);
}

} // namespace rocks::material
