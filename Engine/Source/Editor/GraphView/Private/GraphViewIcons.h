#pragma once

#include <UiCore/VectorImageKey.h>

// GraphView 화면 고유 아이콘이다(Engine/Content/Editor/Icons/GraphView — 흰색 그림(선 두께 1.5),
// 칠할 색을 준다). 연결 표지는 16 px, 핀 그림은 핀 상자 크기다. 공용 의미(성공·오류)는 UiCore
// CoreIcons를 쓴다.
namespace rocks::editor::graph_icons {

// 변환 노드를 거쳐 잇는다(원 안의 마름모와 양쪽 선 — UE Graph.ConnectorFeedback.ViaCast).
inline constexpr ui::VectorImageKey ConnectConversion =
    ui::VectorImageKey::FromPath("GraphView/ConnectConversion");
// 놓으면 새 노드를 고른다(노드 상자와 더하기 — UE Graph.ConnectorFeedback.NewNode).
inline constexpr ui::VectorImageKey PlaceNode = ui::VectorImageKey::FromPath("GraphView/PlaceNode");

// 찾은 결과 줄의 노드와 주석이다(UE GraphEditor.NodeGlyph).
inline constexpr ui::VectorImageKey FindNode = ui::VectorImageKey::FromPath("GraphView/FindNode");
inline constexpr ui::VectorImageKey FindComment =
    ui::VectorImageKey::FromPath("GraphView/FindComment");

// 이동 줄에서 지금 그래프가 주 그래프인지 하위 그래프인지다(24 px — UE GraphEditor.EventGraph_24x와
// GraphEditor.SubGraph_24x).
inline constexpr ui::VectorImageKey MainGraph = ui::VectorImageKey::FromPath("GraphView/MainGraph");
inline constexpr ui::VectorImageKey SubGraph = ui::VectorImageKey::FromPath("GraphView/SubGraph");

// 화살표의 머리다(오른쪽을 가리킨다 — 진행 방향으로 돌려 그린다, 11.4.23절 GD-V170).
inline constexpr ui::VectorImageKey ArrowHead = ui::VectorImageKey::FromPath("GraphView/ArrowHead");

// 주석 상자의 오른쪽 아래 크기 조절 손잡이다(빗금 셋 — UE Graph.Node.Comment.Handle).
inline constexpr ui::VectorImageKey CommentHandle =
    ui::VectorImageKey::FromPath("GraphView/CommentHandle");

// 이 노드를 미리보기로 보는 눈이다(UE Icons.Preview — 공용 그림).
inline constexpr ui::VectorImageKey PreviewNode = ui::VectorImageKey::FromPath("Common/Visible");

// 핀 그림이다(흰색, 핀 색을 칠한다 — Docs/Design/NodeGraph 11.4.10절 ME0b). 상자 크기는
// GraphNodeStyle dataPinIconSize(11×11)·flowPinIconSize(9×12)다.
// 데이터 핀 고리(바깥 지름이 상자와 같다)와 연결되면 가운데 점이 있는 고리.
inline constexpr ui::VectorImageKey PinData = ui::VectorImageKey::FromPath("GraphView/PinData");
inline constexpr ui::VectorImageKey PinDataConnected =
    ui::VectorImageKey::FromPath("GraphView/PinDataConnected");
// 흐름 핀 오각 화살표 외곽선과 채움.
inline constexpr ui::VectorImageKey PinFlow = ui::VectorImageKey::FromPath("GraphView/PinFlow");
inline constexpr ui::VectorImageKey PinFlowConnected =
    ui::VectorImageKey::FromPath("GraphView/PinFlowConnected");

} // namespace rocks::editor::graph_icons
