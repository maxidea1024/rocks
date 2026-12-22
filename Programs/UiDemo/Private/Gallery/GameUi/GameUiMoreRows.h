#pragma once

#include "GameUiPage.h"

namespace rocks::ui::gallery {

// UserWidget 애니메이션 견본 값이다(길이 초, 불투명도 시작·끝, 글자 이동 논리 픽셀 — self-test도
// 쓴다).
inline constexpr float GameUiAnimationSeconds = 1.0f;
inline constexpr float GameUiAnimationStartOpacity = 0.2f;
inline constexpr float GameUiAnimationEndOpacity = 1.0f;
inline constexpr float GameUiAnimationTravel = 60.0f;

// Game UI 탭 GL1d 행(39.7절 — 입력 장치별 보이기·객체 목록·값 바인딩·UserWidget 애니메이션)과
// 자막 견본을 더한다. 첫 실패는 status에 남는다.
void AddGameUiMoreRows(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                       BuildStatus& status) noexcept;

} // namespace rocks::ui::gallery
