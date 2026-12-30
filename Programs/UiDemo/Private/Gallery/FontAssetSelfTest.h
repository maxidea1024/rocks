#pragma once

#include "GalleryWindow.h"

namespace rocks::ui {

class ManualClock;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class GalleryMaterials;

// 글꼴 에셋 견본의 self-test다(Docs/Design/Font 14.7절 5항 — 323). 쿠킹한 GalleryFont를 푼 결과가
// 문자마다 맞는 face와 로딩 방식인지, Text 탭 레이블이 그 face로만 그리는지, 라틴의 폭이 기본
// 글꼴과 다른지 본다. materials가 null이면(쿠킹 없음) 안내 글자를 본다. 끝나면 Widgets 탭으로
// 돌아간다. 실패하면 까닭을 Error로 남기고 거짓이다.
bool VerifyFontAssets(Application& app, DockManager& area, GalleryWindow& gallery,
                      GalleryMaterials* materials, ManualClock& clock,
                      const Geometry& viewport) noexcept;

} // namespace rocks::ui::gallery
