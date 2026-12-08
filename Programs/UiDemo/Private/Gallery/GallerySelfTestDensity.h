#pragma once

#include "GalleryWindow.h"

namespace rocks::ui::gallery {

// 밀도 전환 self-test다(Docs/Design/UiToolkit 42.7절 UWS5 — 296). app에 표준 등록부(기본 밀도)를
// 붙이고 Widgets 표 첫 행 내용의 원하는 폭을 잰 뒤, Comfortable에서 모든 최상위 탭이 그려지고 첫
// 행이 넓어지는지, Compact에서 좁아지는지, Default에서 처음과 같은지 본다. 끝에 등록부를 뗀다(뒤
// 단계는 이전과 같은 조건). 실패하면 까닭을 Error로 남기고 false다.
bool VerifyGalleryDensity(Allocator& allocator, Application& app, DockManager& area,
                          GalleryWindow& gallery, const Geometry& viewport) noexcept;

} // namespace rocks::ui::gallery
