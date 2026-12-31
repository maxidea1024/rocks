#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphWireCurve.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

class GraphCanvas;
struct GraphActiveCanvas;

// 그래프 에셋 편집기의 창 명령이 나눠 쓰는 동작이다(Home, 연결선 모양). 창 명령 목록은 창보다
// 오래 살 수 있으므로(host 메뉴 문맥이 쥔다) 모두 캔버스를 약하게 잡는다.

// 그래프 편집기 툴바의 아이콘이다(출력 노드로 가기, 자동 정렬, 연결선 모양).
inline constexpr ui::VectorImageKey GraphHomeIcon = ui::VectorImageKey::FromPath("GraphView/Home");
inline constexpr ui::VectorImageKey GraphAutoArrangeIcon =
    ui::VectorImageKey::FromPath("GraphView/AutoArrange");
inline constexpr ui::VectorImageKey GraphWireStyleIcon =
    ui::VectorImageKey::FromPath("GraphView/WireStyle");

// 캔버스가 살아 있고 모델이 있으면 그 캔버스다. 창이 내용을 놓은 뒤나 닫힌 뒤면 비어 있다.
ROCKS_GRAPHVIEW_API SharedPtr<GraphCanvas>
LockOpenGraphCanvas(const WeakPtr<GraphCanvas>& canvas) noexcept;

// 연결선을 shape로 그리게 하는 라디오 명령이다. 열린 그래프가 있을 때만 켜지고, 캔버스의 지금
// 모양이면 체크된다.
//
// 사용 예:
//   (void)list.Map(CurveWiresCommand, GraphWireShapeAction(canvas, GraphWireShape::Curve));
ROCKS_GRAPHVIEW_API ui::CommandAction GraphWireShapeAction(WeakPtr<GraphCanvas> canvas,
                                                           GraphWireShape shape) noexcept;

// 위와 같되 부를 때의 활성 캔버스에 한다(탭이 여럿인 창 — GraphTabs::Active). active는 null이
// 아니다.
ROCKS_GRAPHVIEW_API ui::CommandAction GraphWireShapeAction(SharedPtr<GraphActiveCanvas> active,
                                                           GraphWireShape shape) noexcept;

// 보이는 그래프에서 종류가 homeTypes에 드는 첫 노드(문서 순서)를 골라 보기 가운데에 둔다. 배율은
// 그대로다. 그런 노드가 없으면 보기 가운데를 원점으로 옮긴다. 옮겼으면 참이다.
// 거짓: 모델이 없거나 읽지 못함·원점으로 가야 하는데 캔버스가 배치 전(Warning), 캔버스 그래프가
// 문서에 없음(Error).
//
// 사용 예(머티리얼 편집기 Home):
//   const Name result[] = {materialOutputType};
//   (void)GoToGraphHome(canvas, result);
ROCKS_GRAPHVIEW_API bool GoToGraphHome(GraphCanvas& canvas, Span<const Name> homeTypes) noexcept;

} // namespace rocks::editor
