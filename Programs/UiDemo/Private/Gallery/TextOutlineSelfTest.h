#pragma once

#include "GalleryParts.h"

// 글자 외곽선 실제 경로 self-test다(Docs/Design/UiToolkit 45.2절 TX-OL). 갤러리 FontText(실제
// FreeType stroker 래스터)로 셰이핑한 레이블에 외곽선을 주고 그리기 목록을 기록해, 외곽선 글리프가
// 채움 글리프와 다른 텍스처 자리이고 두께만큼 크며 채움보다 먼저 기록되는지 본다. 배율 2 창에서도
// 같은지 본다. 실패한 단계는 Error로 남기고 거짓이다.
namespace rocks::ui::gallery {

bool VerifyTextOutline(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
