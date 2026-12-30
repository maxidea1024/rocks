#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 대상을 고른 동안 노드 안에 보일 내용(재생 위치 슬라이더 등)을 주는 편집기의 처리기다
// (Docs/Design/NodeGraph 11.4.24절 GD-V182). GraphCanvas::SetNodeLiveContentSource가 건다.
// 캔버스마다 하나다. 본문(GraphNodeBodySource)과 달리 문서의 접힘을 따르지 않고 노드마다 크기가
// 다르다. 소유 스레드에서 불리고, 처리기 안에서 캔버스와 그래프를 바꾸지 않는다.
//
// 사용 예:
//   class Sliders final : public GraphNodeLiveContentSource {
//       Optional<Vec2> LiveContentSize(const nodegraph::GraphNode& node) const noexcept override {
//           return hasTarget_ && PlaysClip(node) ? Optional<Vec2>({100.0f, 20.0f})
//                                                : Optional<Vec2>();
//       }
//       Result<SharedPtr<ui::Element>> MakeLiveContent(Guid node) noexcept override {
//           return MakeSlider(node);
//       }
//   };
//   canvas->SetNodeLiveContentSource(sliders);
//   canvas->RefreshNodeLiveContent();   // 대상을 고르거나 없앤 뒤
class GraphNodeLiveContentSource {
public:
    virtual ~GraphNodeLiveContentSource() noexcept = default;

    // 이 노드의 실행 칸의 크기다(그래프 단위, 여백 포함). 비면 없다. 폭은 최소이고 노드의 폭까지
    // 늘어난다. 재경유 점, 테두리 노드, 연결 노드와 핀 목록을 모르는 노드는 묻지 않는다.
    virtual Optional<Vec2> LiveContentSize(const nodegraph::GraphNode& node) const noexcept = 0;

    // 실행 칸의 내용을 만든다. 노드 Element 하나에 한 번 부르고, 노드를 다시 채울 때는 같은 것을
    // 쓴다. 보임은 캔버스가 정한다. 실패하면 자리를 비워 두고 Warning을 남긴다.
    virtual Result<SharedPtr<ui::Element>> MakeLiveContent(Guid node) noexcept = 0;
};

} // namespace rocks::editor
