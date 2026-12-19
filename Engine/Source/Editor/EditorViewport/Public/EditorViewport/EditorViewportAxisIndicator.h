#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <UiCore/Geometry.h>
#include <UiCore/PaintList.h>

// 편집 viewport 왼쪽 아래 축 표시다(Docs/Design/RocksStrata 37.14절 6 STD226 — UE
// FEditorViewportClient::DrawAxes).
namespace rocks::editor {

// 자리·길이(논리 단위 — UE 값)다: 원점은 왼쪽에서·아래에서 45, 축 길이 25, 글자 중심은 축 끝에서 12
// 더 나간 곳이다.
inline constexpr float EditorViewportAxisOriginInset = 45.0f;
inline constexpr float EditorViewportAxisLength = 25.0f;
inline constexpr float EditorViewportAxisLabelDistance = 12.0f;
// 요소가 이보다 작으면(가로·세로) 그리지 않는다.
inline constexpr float EditorViewportAxisMinElementSize = 90.0f;

// 세계 축 X·Y·Z의 화면 방향(오른쪽 +x, 아래 +y — 길이 1 이하)이다: view 회전의 (오른쪽 성분,
// −위 성분). 원근·직교 같다(카메라 회전만 쓴다).
//
// 사용 예:
//   Vec2 axes[3];
//   EditorViewportAxisScreenVectors(camera.ViewRotation(), axes);
ROCKS_EDITORVIEWPORT_API void EditorViewportAxisScreenVectors(const Rotator<double>& rotation,
                                                              Vec2 (&out)[3]) noexcept;

// geometry(viewport 요소) 왼쪽 아래에 축 표시를 기록한다: 축마다 그림자 선 → 축 선(AA 두께 1.5) →
// 글자(SVG, 그림자 먼저), 마지막에 원점 칸 둘. 요소가 EditorViewportAxisMinElementSize보다 작으면
// 아무것도 기록하지 않는다. 화면 길이가 1 미만인 축(화면에 거의 수직)은 건너뛴다. 오류: PaintList
// 기록 오류.
ROCKS_EDITORVIEWPORT_API Result<void>
PaintEditorViewportAxisIndicator(ui::PaintList& list, const ui::Geometry& geometry,
                                 const Rotator<double>& rotation, int32 layer) noexcept;

} // namespace rocks::editor
