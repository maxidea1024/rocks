#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 1×1 중간 회색(128) JPEG를 로컬 HTTP 서버에서 받아 실제 렌더 타깃 픽셀을 확인한다.
int VerifyRemoteImagePixels(Allocator& allocator, UiRenderer& renderer, StringView url) noexcept;

} // namespace rocks::ui
