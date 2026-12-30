#pragma once

#include "../GalleryParts.h"

// Web Images 탭 상태 기계 self-test다(Docs/Design/UiToolkit 16.12절 확인 1–6항). 창에 붙이지 않은
// 페이지를 견본 6칸과 가짜 WebImageLoader로 만들어 네트워크 없이 상태를 직접 넘긴다: 처음 버튼,
// Start·Pump의 동시 상한, 완료·실패 반영, Stop의 요청 놓기, 다시 Start(즉시 완료·거절), 캐시 삭제
// 중 버튼·Reset. 화면 안 우선·내려놓기는 ToolTests Native.RemoteImage.gallery-priority 몫이다.
// 실패한 단계는 Error로 남기고 거짓이다.
namespace rocks::ui::gallery {

bool VerifyWebImagesState(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
