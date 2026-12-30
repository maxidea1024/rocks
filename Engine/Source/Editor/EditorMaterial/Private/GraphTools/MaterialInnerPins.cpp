#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInnerPins.h"

#include "MaterialConvertEdit.h"
#include "MaterialGraphEdit.h"
#include "MaterialNodeDraft.h"
#include "MaterialOperatorEdit.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

namespace {

// undo 이름이다(UE SGraphNodeMaterialConvert).
constexpr TextLiteral AddConnectionTitle =
    Loc("MaterialEditor.InnerPins.AddConnection", "Convert Node: Add Connection");
constexpr TextLiteral BreakConnectionsTitle =
    Loc("MaterialEditor.InnerPins.BreakConnections", "Convert Node: Break Connections");
constexpr TextLiteral SetValueTitle =
    Loc("MaterialEditor.InnerPins.SetDefaultValue", "Set Pin Default Value");

} // namespace

MaterialInnerPins::MaterialInnerPins(Allocator& allocator,
                                     const material::MaterialNodeCatalog& catalog,
                                     WeakPtr<GraphCanvas> canvas) noexcept
    : allocator_(allocator), catalog_(catalog), canvas_(Move(canvas)) {
}

bool MaterialInnerPins::HasInnerPins(const nodegraph::GraphNode& node) const noexcept {
    const material::MaterialNodeDefinition* definition = catalog_.Find(node.type);
    return definition != nullptr && definition->type == MaterialConvertNodeType;
}

Result<void> MaterialInnerPins::ReadInnerPins(const nodegraph::GraphReadView& view,
                                              const nodegraph::Graph& graph,
                                              const nodegraph::GraphNode& node,
                                              GraphInnerPinSet& out) const noexcept {
    return ReadMaterialConvertPins(allocator_, catalog_, view, graph, node, out);
}

void MaterialInnerPins::Connect(Guid node, const GraphInnerLink& link) noexcept {
    (void)EditMaterialGraph(
        canvas_, catalog_, allocator_, AddConnectionTitle, "connect the parts of a node",
        [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& list) noexcept {
            return BuildConnectMaterialConvert(context, node, link, list);
        });
}

void MaterialInnerPins::Break(Guid node, const GraphInnerPinRef& pin) noexcept {
    (void)EditMaterialGraph(
        canvas_, catalog_, allocator_, BreakConnectionsTitle, "disconnect the parts of a node",
        [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& list) noexcept {
            return BuildBreakMaterialConvert(context, node, pin, list);
        });
}

bool MaterialInnerPins::SetValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept {
    return EditMaterialGraph(
        canvas_, catalog_, allocator_, SetValueTitle, "set a default value of a node",
        [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& list) noexcept {
            return BuildMaterialConvertValue(context, node, pin, value, list);
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
