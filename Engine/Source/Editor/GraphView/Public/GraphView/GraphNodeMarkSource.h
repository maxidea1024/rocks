#pragma once

#include <Base/Guid.h>
#include <GraphView/GraphNodeMark.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 노드의 표시를 주고 누름을 받는 편집기의 처리기다(Docs/Design/NodeGraph 11.4.25절 GD-V184).
// GraphCanvas::SetNodeMarkSource가 건다. 캔버스마다 하나다. 소유 스레드에서 불린다. 문서는 바뀌지
// 않으므로 읽기 전용 그래프에서도 누를 수 있다.
//
// 사용 예:
//   class Watched final : public GraphNodeMarkSource {
//       GraphNodeMark Mark(Guid node) const noexcept override {
//           return IsWatched(node) ? GraphNodeMark{.icon = EyeIcon, .color = ColorOf(node)}
//                                  : GraphNodeMark{};
//       }
//       void Press(Guid node) noexcept override {
//           ToggleVisible(node);
//           canvas->RefreshNodeMarks();
//       }
//       Text ToolTip(Guid node) const noexcept override {
//           return Text(IsVisible(node) ? HideText : ShowText);
//       }
//   };
//   canvas->SetNodeMarkSource(watched);
class GraphNodeMarkSource {
public:
    virtual ~GraphNodeMarkSource() noexcept = default;

    // node의 표시다. 화면 둘레에 처음 보일 때와 RefreshNodeMarks 뒤에만 묻는다. 이 안에서 캔버스를
    // 바꾸지 않는다.
    virtual GraphNodeMark Mark(Guid node) const noexcept = 0;

    // 표시를 눌렀다 같은 표시 위에서 놓았다. 이 안에서 RefreshNodeMarks를 불러도 된다.
    virtual void Press(Guid node) noexcept = 0;

    // 표시에 머물 때 뜨는 글이다. 접근성 설명으로도 쓴다. 비면 툴팁이 없다.
    virtual Text ToolTip(Guid node) const noexcept = 0;
};

} // namespace rocks::editor
