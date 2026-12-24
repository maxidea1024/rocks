#pragma once

#include "GalleryWindow.h"

namespace rocks::ui::gallery {

// 코드 탭의 self-test다(Docs/Design/UiToolkit 53.13.7절 — 322). 글자를 치고 되돌리는 것, 진단을
// 가리켰을 때의 툴팁, 10만 줄 문서에서 찾아 그 줄로 가는 것을 본다. 끝나면 바꾼 값을 되돌린다.
// 실패하면 까닭을 Error로 남기고 거짓이다.
bool VerifyGalleryCode(Application& app, DockManager& area, const CodePage& page,
                       const Geometry& viewport) noexcept;

} // namespace rocks::ui::gallery
