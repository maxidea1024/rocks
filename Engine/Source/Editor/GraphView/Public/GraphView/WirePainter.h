#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/GraphWireLook.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::ui {

struct Geometry;
class PaintList;

} // namespace rocks::ui

namespace rocks::editor {

// 캐시한 선분을 다시 쓰는 시작–끝 차의 허용 오차다(패널 px). pan은 두 끝점을 같은 만큼 옮기지만
// 부동소수 뺄셈의 끝자리가 달라질 수 있어 정확히 같기를 요구하지 않는다.
inline constexpr float GraphWireSegmentReuseTolerance = 0.01f;

// 연결선 하나의 선분 캐시다(시작점 기준 상대 점). 곡선 모양은 시작–끝 차와 두 방향에만 달려
// 있으므로 (접선이 패널 거리로 정해진다 — GD-V8) pan은 선분을 다시 만들지 않고 옮기기만 한다.
// 확대·끝 노드 이동은 차가 바뀌어 다시 나눈다. 모양(GD-V36)이 바뀌거나 꺾은선의 확대 배율이
// 바뀌어도 다시 나눈다.
struct GraphWireSegments {
    explicit GraphWireSegments(Allocator& allocator) noexcept : points(allocator) {
    }

    Vec2 delta{};
    nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output;
    nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input;
    GraphWireForm form;
    bool valid = false;
    Array<Vec2> points;
};

// 연결선 그리기다(Docs/Design/NodeGraph 11.4절 NG5b2 — UE
// FConnectionDrawingPolicy::DrawConnection). form 모양(ComputeWirePath — 곡선은 평탄도
// WireFlatnessTolerance 안까지, 꺾은선은 둥근 꺾임까지)으로 나눠 PaintList::TryAddLines로 그린다.
// 선마다 GraphWireSegments를 따로 쥐게 하고, 이 객체는 절대 좌표 임시 목록과 다시 나눈 횟수만
// 쥔다(캔버스 수명 동안 하나 — 매 프레임 만들지 않는다).
//
// 사용 예:
//   WirePainter painter(allocator);
//   GraphWireSegments segments(allocator);
//   (void)painter.Paint(list, geometry, segments, start, end, PinDirection::Output,
//                       PinDirection::Input, GraphWireForm{}, look, layer);
//
// 수명: 소유자(연결선 층)와 같다. 소유 스레드 전용이다.
class ROCKS_GRAPHVIEW_API WirePainter {
public:
    explicit WirePainter(Allocator& allocator) noexcept;

    // start → end(geometry 로컬 = 패널 좌표) 선을 form 모양·look으로 그린다. segments가 같은 차·
    // 방향·모양(꺾은선이면 배율까지)의 선분을 쥐고 있으면 다시 나누지 않는다. 오류: 비유한 끝점
    // InvalidArgument(segments는 무효로 남는다), 할당 실패, 그리기 목록 오류.
    Result<void> Paint(ui::PaintList& list, const ui::Geometry& geometry,
                       GraphWireSegments& segments, Vec2 start, Vec2 end,
                       nodegraph::PinDirection startDirection, nodegraph::PinDirection endDirection,
                       const GraphWireForm& form, const GraphWireLook& look, int32 layer) noexcept;

    // 선분을 다시 나눈 횟수다(진단·시험 — pan은 늘리지 않고 끝 노드 이동은 닿은 선만큼 늘린다).
    uint64 BuildCount() const noexcept {
        return buildCount_;
    }

private:
    Array<Vec2> scratch_;
    uint64 buildCount_ = 0;
};

} // namespace rocks::editor
