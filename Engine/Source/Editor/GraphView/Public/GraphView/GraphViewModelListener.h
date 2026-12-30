#pragma once

#include <NodeGraph/GraphChange.h>

namespace rocks::editor {

// 그래프 화면 모델의 통지를 받는다(Docs/Design/NodeGraph 11.4절 NG5a). 화면은 이 통지로 다시
// 그린다(revision을 비교하지 않는다). 소유 스레드에서 불린다.
//
// OnModelChanged: 편집·undo·redo·취소·migration·등록표 반영 묶음이 모두 온다. own은 이 모델의 호출
// (Execute·bracket·Undo·Redo)이 낸 묶음인지다 — 아니면(다른 화면·자동화·셸의 문서 bracket 취소)
// 화면은 여러 프레임 몸짓과 cache를 취소한다(GD-V12). 콜백 안의 모델 변경 호출은 Busy다.
//
// OnModelClosed: 모델이 문서에서 떨어졌다(세션 패키지가 닫힘 — 읽기 전용, Read는 NotFound). 다시
// 오지 않는다.
//
// 수명: GraphViewModel::RemoveListener까지 또는 모델이 사라질 때까지 산다.
//
// 사용 예:
//   class Canvas final : public GraphViewModelListener {
//       void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override {
//           if (!own) { CancelGesture(); }
//           InvalidatePaint();
//       }
//   };
class GraphViewModelListener {
public:
    virtual void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept = 0;
    virtual void OnModelClosed() noexcept {
    }

protected:
    ~GraphViewModelListener() = default;
};

} // namespace rocks::editor
