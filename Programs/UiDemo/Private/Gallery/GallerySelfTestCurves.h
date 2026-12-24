#pragma once

#include "GalleryWindow.h"

namespace rocks::ui::gallery {

// 곡선 탭과 타임라인 탭의 self-test다(Docs/Design/UiToolkit 53.12.9절 — 320·321). 곡선 화면에서 끈
// 키가 소스와 칸을 나눈 보기에 보이고 Esc로 돌아오는지, 분포 칸의 미리보기가 곡선을 여는지, 트랙
// 화면의 확대를 곡선 화면이 따르고 트랙 막대가 함께 옮겨지는지 본다. 끝나면 바꾼 값을 되돌린다.
// 실패하면 까닭을 Error로 남기고 거짓이다.
bool VerifyGalleryCurves(Application& app, DockManager& area, const CurvesPage& page,
                         const Geometry& viewport) noexcept;
bool VerifyGalleryTimeline(Application& app, DockManager& area, const TimelinePage& page,
                           const Geometry& viewport) noexcept;

} // namespace rocks::ui::gallery
