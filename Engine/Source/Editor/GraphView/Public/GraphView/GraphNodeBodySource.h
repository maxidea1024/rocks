#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NodeGraph/GraphReadView.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 노드 안에 보일 본문(머티리얼의 결과 그림 등)을 주는 편집기의 처리기다(Docs/Design/NodeGraph
// 11.4.17절 GD-V141 — UE SGraphNode::CreateBelowPinControls). GraphCanvas::SetNodeBodySource가
// 건다. 본문을 가질 수 있는 노드의 제목에는 접는 화살표가 있고, 펼친 노드(NodeLayout::collapsed
// 거짓)만 본문을 만든다. 소유 스레드에서 불리고, 부르는 동안 문서를 고치지 않는다.
//
// 사용 예:
//   class Pictures final : public GraphNodeBodySource {
//       bool HasBody(const nodegraph::GraphNode& node) const noexcept override {
//           return catalog_.ShowsPicture(node.type);
//       }
//       Vec2 BodySize() const noexcept override { return {106.0f, 106.0f}; }
//       Result<SharedPtr<ui::Element>> MakeBody(Guid node) noexcept override {
//           return MakePicture(node);
//       }
//   };
//   canvas->SetNodeBodySource(pictures);
class GraphNodeBodySource {
public:
    virtual ~GraphNodeBodySource() noexcept = default;

    // 이 노드가 본문을 가질 수 있는지다(거짓이면 화살표도 없다). 재경유 점과 핀 목록을 모르는
    // 노드는 묻지 않는다.
    virtual bool HasBody(const nodegraph::GraphNode& node) const noexcept = 0;

    // 본문이 차지하는 크기다(그래프 단위 — 여백 포함, 모든 노드가 같다).
    virtual Vec2 BodySize() const noexcept = 0;

    // 펼친 노드의 본문을 만든다. 노드 Element를 다시 만들 때마다 불리므로 상태는 처리기가 노드
    // id로 쥔다. 실패하면 자리는 비워 두고 Warning을 남긴다.
    virtual Result<SharedPtr<ui::Element>> MakeBody(Guid node) noexcept = 0;
};

} // namespace rocks::editor
