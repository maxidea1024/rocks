#pragma once

#include <UiCore/VectorImageKey.h>

// GraphView 화면 고유 아이콘이다(Engine/Content/Editor/Icons/GraphView — 16 px, 흰 stroke 1.5, 테마
// tint로 칠한다). 공용 의미(성공·오류)는 UiCore CoreIcons를 쓴다.
namespace rocks::editor::graph_icons {

// 변환 노드를 거쳐 잇는다(원 안의 마름모와 양쪽 선 — UE Graph.ConnectorFeedback.ViaCast).
inline constexpr ui::VectorImageKey ConnectConversion =
    ui::VectorImageKey::FromPath("GraphView/ConnectConversion");
// 놓으면 새 노드를 고른다(노드 상자와 더하기 — UE Graph.ConnectorFeedback.NewNode).
inline constexpr ui::VectorImageKey PlaceNode = ui::VectorImageKey::FromPath("GraphView/PlaceNode");

} // namespace rocks::editor::graph_icons
