#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeActivity.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 도는 그래프의 상태를 주는 편집기의 처리기다(Docs/Design/NodeGraph 11.4.24절 GD-V178).
// GraphCanvas::SetNodeActivitySource가 건다. 캔버스마다 하나다. 소유 스레드에서 불리고, 처리기
// 안에서 캔버스와 그래프를 바꾸지 않는다.
//
// 사용 예:
//   class Running final : public GraphNodeActivitySource {
//       GraphNodeActivity Activity(const nodegraph::GraphNode& node) const noexcept override {
//           const float weight = WeightOf(node.id);
//           return {.kind = weight > 0.0f ? GraphNodeActivityKind::Running
//                                         : GraphNodeActivityKind::Idle,
//                   .level = weight,
//                   .caption = PercentOf(weight)};
//       }
//       Result<Text> Caption(Guid node, uint32 caption) const noexcept override {
//           return Result<Text>::Success(MakePercentText(caption));
//       }
//   };
//   canvas->SetNodeActivitySource(running);
//   canvas->RefreshNodeActivity();   // 값이 바뀐 프레임마다
class GraphNodeActivitySource {
public:
    virtual ~GraphNodeActivitySource() noexcept = default;

    // 이 노드의 지금 상태다. 갱신마다 그래프의 모든 노드에 묻는다. 배열을 읽는 정도로 싸야 한다.
    virtual GraphNodeActivity Activity(const nodegraph::GraphNode& node) const noexcept = 0;

    // caption 번호의 글이다. 화면에 보이는 노드의 번호가 바뀐 때만 묻는다. 여러 줄이어도 된다.
    // 실패하면 글 없이 두고 Warning을 남긴다.
    virtual Result<Text> Caption(Guid node, uint32 caption) const noexcept = 0;
};

} // namespace rocks::editor
