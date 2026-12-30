#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>

// 편집 viewport 바닥 격자다(Docs/Design/RocksStrata 37.14절 3 STD223 — UE
// FGridWidget::DrawNewGrid의 단계·흐려짐을 선으로, 직교는 DrawGridSection).
namespace rocks::editor {

// EditorFramework 셸 장면 서비스의 view 요소 목록이다(EditorFramework/Rendering/SceneViewElements.h
// — EditorViewport는 EditorFramework를 비공개로 쓰므로 여기서는 이름만 둔다).
class SceneViewElements;

// 원근 격자 단계 수(가는·굵은·가장 굵은 — UE 1 m·10 m·100 m)다.
inline constexpr uint32 EditorViewportGridTiers = 3;
// 원근 격자 단계마다 중심에서 한쪽으로 놓는 선 수다(반경 = 이 값 × 간격).
inline constexpr int32 EditorViewportGridHalfLines = 50;
// 원근 격자 선 하나(지름)를 나누는 조각 수다(조각마다 거리 흐려짐 알파).
inline constexpr uint32 EditorViewportGridSegments = 32;
// 직교 격자 가는 선 사이의 최소 픽셀이다.
inline constexpr double EditorViewportOrthoGridMinPixels = 8.0;

// 카메라 높이 height(cm, 격자 평면 z = 0에서의 거리)에서 원근 격자의 가장 가는 간격(cm)이다:
// 100 × 10ⁿ, n = max(0, ⌊log₁₀(height ÷ 1000)⌋). 유한하지 않은 값은 100이다.
ROCKS_EDITORVIEWPORT_API double EditorViewportPerspectiveGridSpacing(double height) noexcept;

// 직교 한 픽셀 길이 unitsPerPixel(cm)에서 직교 격자의 가는 간격(cm)이다: 10^⌈log₁₀(8 × u)⌉, 최소 1.
ROCKS_EDITORVIEWPORT_API double EditorViewportOrthoGridSpacing(double unitsPerPixel) noexcept;

// camera의 격자 선을 out의 World 그룹에 더한다(37.14절 3). pixelSize는 view 물리 픽셀 크기(직교
// 화면 범위)다. 원근은 z = 0 평면의 세 단계 선(카메라 바로 아래 중심, 거리 흐려짐 알파)과 축선
// 둘(y = 0 X 색·x = 0 Y 색, UE 원근 약화 색), 직교는 보기 종류 평면(원점을 지남)의 가는·굵은 선과
// 축선(축 색 그대로)이다. 오류: 카메라 값이 유한하지 않거나 크기가 0 이하면
// InvalidArgument(아무것도 더하지 않는다), 할당 실패(그때까지 더한 선은 남는다 — 부르는 쪽이 목록을
// 버린다).
//
// 사용 예(view 공급자):
//   return AppendEditorViewportGrid(view->Navigation().Camera(), view->PixelSize(), out);
ROCKS_EDITORVIEWPORT_API Result<void> AppendEditorViewportGrid(const EditorViewportCamera& camera,
                                                               IntVec2 pixelSize,
                                                               SceneViewElements& out) noexcept;

} // namespace rocks::editor
