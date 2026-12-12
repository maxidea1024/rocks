#pragma once

namespace rocks::editor {

class GraphEditSession;

// 그래프 세션 표(GraphEditing)의 세션 수명 통지를 받는다(Docs/Design/NodeGraph 11.4절 NG5a — 그래프
// 화면 모델이 세션 주소를 쥐므로 세션이 사라지기 전에 손을 떼야 한다). 소유 스레드에서 불린다.
//
// OnSessionClosing은 세션을 부수기 직전에 온다: 패키지 닫기·다시 열기(AssetEditing 통지),
// GraphEditing 소멸. 콜백 안에서 session의 구독(GraphEditSession::RemoveListener)과 이
// 구독(GraphEditing:: RemoveListener)을 뗄 수 있다. 콜백 안의 GraphEditing::Open은 Busy이고, 패키지
// 닫기는 계약 위반이다(Fatal).
//
// 수명: GraphEditing::RemoveListener까지 또는 GraphEditing이 사라질 때까지 산다.
//
// 사용 예:
//   class Model final : public GraphEditingListener {
//       void OnSessionClosing(GraphEditSession& session) noexcept override {
//           if (&session == session_) { Detach(); }
//       }
//   };
class GraphEditingListener {
public:
    virtual void OnSessionClosing(GraphEditSession& session) noexcept = 0;

protected:
    ~GraphEditingListener() = default;
};

} // namespace rocks::editor
