#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 1×1 중간 회색(128) JPEG를 로컬 HTTP 서버에서 받아 실제 렌더 타깃 픽셀을 확인한다.
// --web-image-test 실패 종료 코드다(Docs/Design/UiToolkit 16.8절).
inline constexpr int RemoteImagePixelsFailed = 12;

// --web-image-test=<URL>: 원격 이미지 하나를 받아 오프스크린에 그리고 픽셀(중립 회색·불투명)을
// 비교한다(RemoteImage.ko.md 8장 — 시험 서버는 Rocks.ToolTests가 띄운다). 성공 0, 실패
// RemoteImagePixelsFailed(원인은 Error 로그).
int VerifyRemoteImagePixels(Allocator& allocator, UiRenderer& renderer, StringView url) noexcept;

} // namespace rocks::ui
