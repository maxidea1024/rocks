#pragma once

#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>

// 그래프 안에서 이름을 고치는 글 칸의 자리와 키다. 주석(Docs/Design/NodeGraph 11.4.12절 GD-V95)과
// 노드(11.4.21절 GD-V161)가 함께 쓴다.
namespace rocks::ui {

class EditableTextBox;
struct Geometry;
struct KeyEvent;

} // namespace rocks::ui

namespace rocks::editor {

// 이름 고치는 글자의 가장 작은 크기다(글꼴 크기 — 축소한 보기에서도 읽는다. UE 글 칸의 기본 글꼴과
// 같다).
inline constexpr float GraphRenameTextPixels = 10.0f;
// 이름 고치는 칸의 최소 폭이다(px).
inline constexpr float GraphRenameMinWidth = 160.0f;

// 칸이 받은 키로 할 일이다.
enum class GraphRenameKey : uint8 {
    // 글 칸에 넘긴다.
    PassOn,
    // 아무것도 하지 않고 여기서 끝낸다.
    Swallow,
    Commit,
    Cancel
};

// swallowText는 칸을 연 키의 글자가 아직 올 수 있는지다. 그 글자는 이름이 아니므로 버리고, 키를
// 떼거나 다른 키를 누르면 거짓이 된다. multiline이면 Shift+Enter를 새 줄로 넘긴다.
GraphRenameKey ReadGraphRenameKey(const ui::KeyEvent& key, bool multiline,
                                  bool& swallowText) noexcept;

// 칸을 title(캔버스 좌표) 위에 놓는다. scale은 칸의 글자 배율이다. 칸이 title보다 높으면 overText는
// 위아래 가운데를 맞추고 왼쪽 글자 여백만큼 물러나 글자가 제자리에 있게 한다. 거짓이면 왼쪽 위를
// 맞춘다. title이 보기 밖이면 가까운 가장자리에 둔다(초점이 보이지 않는 칸에 있지 않는다).
Result<void> ArrangeGraphRenameBox(ui::EditableTextBox& box, const ui::Geometry& canvas,
                                   const Box2<float>& title, float scale, bool overText) noexcept;

} // namespace rocks::editor
