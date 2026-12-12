#pragma once

#include <NodeGraph/GraphChange.h>

namespace rocks::editor {

class GraphEditSession;

// 그래프 세션의 변경 통지를 받는다(Docs/Design/NodeGraph 8.7절). 편집·undo·redo·취소·migration
// 묶음이 모두 온다(GraphChangeBatch::cause). session이 AssetId·객체를 알려 준다. 소유 스레드에서
// 불린다. 콜백 안에서 같은 세션을 바꾸는 명령은 Busy다. 편집 통지는 기록(StepRecorded)보다 먼저
// 나가므로 콜백 안에서 읽는 문서 revision은 옛 값이다.
//
// 수명: GraphEditSession::RemoveListener까지 또는 세션이 사라질 때까지 산다.
//
// 사용 예:
//   class Canvas final : public GraphEditListener {
//       void OnGraphEdited(const GraphEditSession& session,
//                          const nodegraph::GraphChangeBatch& batch) noexcept override {
//           Invalidate(batch.changes);
//       }
//   };
class GraphEditListener {
public:
    virtual void OnGraphEdited(const GraphEditSession& session,
                               const nodegraph::GraphChangeBatch& batch) noexcept = 0;

protected:
    ~GraphEditListener() = default;
};

} // namespace rocks::editor
