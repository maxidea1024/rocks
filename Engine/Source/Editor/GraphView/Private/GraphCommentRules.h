#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <GraphView/GraphHit.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 주석 상자의 순수 규칙이다(Docs/Design/NodeGraph 11.4.12절 NG6b — UE SGraphNodeComment·
// SGraphNodeResizable). 캔버스가 부르고 시험이 직접 확인한다.

// 크기를 바꾸는 가장자리 두께다(화면 px — UE HitResultBorderSize 10). 축소했을 때는 배율로 나눠
// 화면에서 같은 두께를 지킨다.
inline constexpr float GraphCommentEdge = 10.0f;
// 제목 띠가 가장자리 두께의 이 배수 이하로 낮으면 띠의 위쪽 일부만 크기 조절이다(UE 1.5·0.4).
inline constexpr float GraphCommentLowTitle = 1.5f;
inline constexpr float GraphCommentLowTitleEdge = 0.4f;
// 선택을 감싸 만들 때의 여백과, 선택이 없을 때의 크기다(UE Bounds 50·NewComment 400×100).
inline constexpr float GraphCommentPadding = 50.0f;
inline constexpr Vec2 GraphCommentDefaultSize{400.0f, 100.0f};
// 크기를 바꿀 때의 최소 크기다(UE 30을 격자에 올린 값 — GD-V94).
inline constexpr float GraphCommentMinSize = 32.0f;
// 새 주석의 색이다(UE GraphEditorSettings DefaultCommentNodeTitleColor). 말풍선의 기본 색도 이
// 색에서 나온다.
inline constexpr LinearColor GraphCommentDefaultColor{0.15f, 0.15f, 0.15f, 0.5f};
// 이름을 고칠 때 글자가 화면에서 이보다 작아지지 않는다(px). 축소한 보기에서도 읽고 쓸 수 있다.
inline constexpr float GraphCommentRenameTextPixels = 12.0f;
// 이름 고치는 칸의 최소 폭이다(px).
inline constexpr float GraphCommentRenameMinWidth = 160.0f;

// 그래프 좌표의 상자 하나다(노드나 주석).
struct GraphBoxItem {
    Guid id;
    Box2<float> box;
    // 주석이면 상자를 옮길 때 안의 것도 함께 옮기는지다(CommentBox::moveContents). 노드는 보지
    // 않는다.
    bool moveContents = true;
};

// 주석 왼쪽 위를 원점으로 한 점 local의 자리다. size는 상자 크기, titleHeight는 제목 띠 아래 끝,
// zoom은 보기 배율이다. 상자 밖과 몸통(제목도 가장자리도 아닌 곳)은 None이다.
GraphCommentZone FindGraphCommentZone(Vec2 size, float titleHeight, float zoom,
                                      Vec2 local) noexcept;

// item이 comment 안에 완전히 들어 있는지다(변이 닿은 것은 든 것이다 — UE IsRectangleContained).
bool GraphCommentHolds(const Box2<float>& comment, const Box2<float>& item) noexcept;

// roots 주석과 함께 움직일 노드와 주석을 모은다(GD-V93). moveContents인 주석마다 완전히 안에 든
// 것을 더하고, 안에 든 주석의 내용도 같은 규칙으로 더한다. roots 자신과 겹친 것은 한 번만 담긴다.
// outNodes·outComments에 이미 있는 것은 그대로 둔다(고른 노드를 먼저 담아 두면 겹치지 않는다).
// 오류: 할당 실패(out은 일부만 찰 수 있다).
Result<void> CollectGraphCommentContents(Span<const GraphBoxItem> nodes,
                                         Span<const GraphBoxItem> comments,
                                         const OrderedSet<Guid>& roots, OrderedSet<Guid>& outNodes,
                                         OrderedSet<Guid>& outComments) noexcept;

// 주석을 그릴 순서(comments의 번호)를 out에 담는다. 넓은 것부터고, 넓이가 같으면 받은 순서다
// (GD-V90 — 안에 든 상자가 늘 위에 온다). 오류: 할당 실패.
Result<void> SortGraphCommentsForPaint(Span<const GraphBoxItem> comments,
                                       Array<usize>& out) noexcept;

// 선택 boxes를 감싸는 새 주석의 상자다(여백 GraphCommentPadding, 네 변을 바깥쪽 격자에 맞춘다).
// boxes가 비었으면 point를 격자에 맞춘 자리에 GraphCommentDefaultSize다.
Box2<float> MakeGraphCommentBox(Span<const Box2<float>> boxes, Vec2 point) noexcept;

// 크기를 바꾸는 여덟 자리인지다(제목·없음은 거짓).
bool IsGraphCommentEdge(GraphCommentZone zone) noexcept;

// start의 zone 가장자리를 끌어 delta만큼 움직인 상자다(GD-V94 — UE SGraphNodeResizable). 끄는 축의
// 크기만 격자(GraphSnapGridSize)에 맞추고, 최소는 GraphCommentMinSize다. 반대쪽 변은 제자리다.
// 가장자리가 아니면 start 그대로다.
Box2<float> ResizeGraphCommentBox(const Box2<float>& start, GraphCommentZone zone,
                                  Vec2 delta) noexcept;

// zone에서 보일 커서다(제목은 이동, 가장자리는 방향별 크기 조절, 없음은 화살표).
input::MouseCursor GraphCommentCursor(GraphCommentZone zone) noexcept;

// 바탕 background 위에서 읽히는 글자색이다(밝기 0.5를 경계로 밝거나 어둡다 — GD-V96).
LinearColor GraphCommentTextColor(const LinearColor& background) noexcept;

} // namespace rocks::editor
