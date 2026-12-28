#pragma once

#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphNodeInnerPins.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

class GraphCanvas;

// Convert 노드의 안쪽 핀이다(Docs/Design/MaterialEditor 15.9절 — UE SGraphNodeMaterialConvert).
// 잇기, 끊기, 값 바꾸기는 저마다 undo 하나다. 실패는 Error 로그다.
//
// 사용 예:
//   auto pins = SharedPtr<MaterialInnerPins>::TryMake(allocator, allocator, catalog,
//                                                     WeakPtr<GraphCanvas>(canvas));
//   canvas->SetNodeInnerPins(SharedPtr<GraphNodeInnerPins>(pins.Value()));
//   ...
//   canvas->SetNodeInnerPins({});   // catalog보다 먼저
//
// UI 스레드 전용이다.
class MaterialInnerPins final : public GraphNodeInnerPins {
public:
    MaterialInnerPins(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                      WeakPtr<GraphCanvas> canvas) noexcept;

    bool HasInnerPins(const nodegraph::GraphNode& node) const noexcept override;
    Result<void> ReadInnerPins(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                               const nodegraph::GraphNode& node,
                               GraphInnerPinSet& out) const noexcept override;
    void Connect(Guid node, const GraphInnerLink& link) noexcept override;
    void Break(Guid node, const GraphInnerPinRef& pin) noexcept override;
    bool SetValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept override;

private:
    Allocator& allocator_;
    const material::MaterialNodeCatalog& catalog_;
    WeakPtr<GraphCanvas> canvas_;
};

} // namespace rocks::editor
