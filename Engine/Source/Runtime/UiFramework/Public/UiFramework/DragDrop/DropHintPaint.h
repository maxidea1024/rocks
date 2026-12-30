#pragma once

#include <UiCore/DropHintState.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/DropTargetStyle.h>

namespace rocks::ui {

class PaintList;

// 드롭 대상 표시를 그린다(Docs/Design/UiToolkit 36.10절 DT1 — UE SDropTarget 오버레이). state가
// None이면 그리지 않는다. 후보·활성·거부는 style의 그 brush를 geometry 상자에 그린다(대상의 내용
// 위에 그리도록 OnPaintOverlay에서 부른다). 그리기 목록 할당 실패는 그 오류다.
//
// 사용 예(대상 요소):
//   void OnDropHintChanged(DropHintState state) noexcept override {
//       hint_ = state;
//       InvalidatePaint();
//   }
//
//   Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override {
//       return PaintDropHint(list, layer, GetGeometry(), hint_, dropStyle_);
//   }
ROCKS_UIFRAMEWORK_API Result<void> PaintDropHint(PaintList& list, int32 layer,
                                                 const Geometry& geometry, DropHintState state,
                                                 const DropTargetStyle& style) noexcept;

} // namespace rocks::ui
