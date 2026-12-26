#pragma once

#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphNodeControls.h>

namespace rocks {

class Allocator;
class TextLiteral;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;
enum class ConvertValueType : uint8;
enum class OperatorKind : uint8;

} // namespace rocks::material

namespace rocks::nodegraph {

enum class PinDirection : uint8;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphCanvas;

// 머티리얼 노드의 단추다(Docs/Design/MaterialEditor 15.9절 — UE SGraphNodeMaterialOperator·
// SGraphNodeMaterialConvert): 입력을 더 둘 수 있는 Operator의 Add Input, Operator 제목의 연산 메뉴,
// Convert의 Add Input과 Add Output(타입을 고르는 메뉴). 편집은 undo 하나고 실패는 Error 로그다.
//
// 사용 예:
//   auto controls = SharedPtr<MaterialNodeControls>::TryMake(allocator, allocator, catalog,
//                                                            WeakPtr<GraphCanvas>(canvas));
//   canvas->SetNodeControls(SharedPtr<GraphNodeControls>(controls.Value()));
//   ...
//   canvas->SetNodeControls({});   // catalog보다 먼저
//
// UI 스레드 전용이다.
class MaterialNodeControls final : public GraphNodeControls {
public:
    MaterialNodeControls(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                         WeakPtr<GraphCanvas> canvas) noexcept;

    GraphNodeControlSet ControlsOf(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node) const noexcept override;
    void Press(Guid node, GraphNodeButton button) noexcept override;
    Result<void> FillMenu(Guid node, GraphNodeButton button,
                          ui::MenuBuilder& menu) noexcept override;

private:
    void AddPin(Guid node, nodegraph::PinDirection direction,
                material::ConvertValueType type) const noexcept;
    void SetKind(Guid node, material::OperatorKind kind) const noexcept;
    Result<void> FillKinds(Guid node, ui::MenuBuilder& menu) noexcept;
    Result<void> FillTypes(Guid node, nodegraph::PinDirection direction,
                           ui::MenuBuilder& menu) noexcept;
    // build(context, commands)가 만든 명령을 title로 실행한다. 명령이 없으면 아무것도 하지 않는다.
    template <typename Build>
    void Edit(const TextLiteral& title, StringView what, Build&& build) const noexcept;

    Allocator& allocator_;
    const material::MaterialNodeCatalog& catalog_;
    WeakPtr<GraphCanvas> canvas_;
};

} // namespace rocks::editor
