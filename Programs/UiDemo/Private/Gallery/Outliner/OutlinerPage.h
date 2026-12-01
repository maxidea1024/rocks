#pragma once

#include "OutlinerView.h"

namespace rocks::ui::gallery {

// 갤러리 Outliner 탭 내용이다(Docs/Design/UiToolkit 26.11절 — UE SSceneOutliner 액터 보기).
// 실패는 원인 오류다(호출자가 로그를 남긴다).
Result<SharedPtr<OutlinerView>> BuildOutlinerPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
