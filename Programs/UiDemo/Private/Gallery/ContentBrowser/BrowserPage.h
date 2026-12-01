#pragma once

#include "BrowserView.h"

namespace rocks::ui::gallery {

// 갤러리 Content Browser 탭 내용이다(Docs/Design/UiToolkit 26.12절 — UE SContentBrowser).
// 실패는 원인 오류다(호출자가 로그를 남긴다).
Result<SharedPtr<BrowserView>> BuildContentBrowserPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
