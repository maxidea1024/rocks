#pragma once

#include <Core/Math/Vector2.h>
#include <GraphView/GraphZoomLevels.h>

namespace rocks::editor {

// 그래프 좌표와 패널 좌표 사이 변환이다(Docs/Design/NodeGraph 11.4절 GD-V2·GD-V3 — UE SNodePanel의
// ViewOffset·ZoomLevel). 그래프 좌표는 NodeLayout::position 단위(1:1에서 패널 로컬 1단위)다.
// 패널 좌표 = (그래프 좌표 − viewOffset) × 배율이고, viewOffset은 패널 왼쪽 위의 그래프 좌표다.
// zoomLevel은 GraphZoomLevels 번호다(범위 밖이면 배율·등급 조회가 가장 가까운 끝으로 자른다).
//
// 사용 예(휠 확대):
//   GraphViewTransform view;
//   view.ZoomAbout(cursor, GraphWheelSteps(event.wheel), ctrlDown);
//   const Vec2 at = view.PanelToGraph(cursor);
struct ROCKS_GRAPHVIEW_API GraphViewTransform {
    Vec2 viewOffset{};
    int32 zoomLevel = GraphDefaultZoomLevel;

    // 지금 단계의 배율·상세 등급이다.
    float Zoom() const noexcept;
    GraphDetail Detail() const noexcept;

    Vec2 GraphToPanel(Vec2 graph) const noexcept;
    Vec2 PanelToGraph(Vec2 panel) const noexcept;

    // delta 단계만큼 확대하되 panelPoint 아래 그래프 점을 제자리에 둔다(UE ChangeZoomLevel 그대로).
    // 전 범위 [0, 19]는 (지금 1:1이고 delta > 0이고 allowLimitBreak) 또는 (지금 1:1보다 큼)일
    // 때만이고, 아니면 [0, 1:1]로 자른다. allowLimitBreak는 Ctrl이다. 단계가 바뀌었는지다(끝에 막혀
    // 그대로여도 viewOffset은 UE처럼 다시 맞춘다).
    bool ZoomAbout(Vec2 panelPoint, int32 delta, bool allowLimitBreak) noexcept;

    // 배율에 가장 가까운 단계로 둔다(UE GetNearestZoomLevel — amount 이상인 첫 단계, 모두보다 크면
    // 기본 단계). viewOffset은 그대로다.
    void SetZoomAmount(float amount) noexcept;

    // 패널 가운데의 그래프 좌표다(북마크·저장 — 중심과 배율로 둔다).
    Vec2 Center(Vec2 panelSize) const noexcept;
    // graphPoint가 패널 가운데에 오게 viewOffset을 둔다.
    void SetCenter(Vec2 graphPoint, Vec2 panelSize) noexcept;

    // 패널 단위 이동량만큼 그래프를 끌어 옮긴다(오른쪽 버튼 pan — 그래프가 커서를 따라간다).
    void Pan(Vec2 panelDelta) noexcept;

    bool operator==(const GraphViewTransform&) const noexcept = default;
};

// 휠 값을 확대 단계 수로 바꾼다(UE OnMouseWheel — 0에서 먼 쪽으로 올림한 정수, 0.2도 1단계). 0이면
// 0이다.
ROCKS_GRAPHVIEW_API int32 GraphWheelSteps(float wheel) noexcept;

} // namespace rocks::editor
