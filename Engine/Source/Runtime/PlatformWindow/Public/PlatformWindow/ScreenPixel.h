#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>

namespace rocks::platform {

// 화면 화소 읽기 한 번의 결과다. position은 OS 화면 좌표(픽셀)의 커서 자리, color는 그 화소의 sRGB
// 바이트다(알파 255).
struct ScreenPixel {
    IntVec2 position{};
    Color color{};
};

// 화면 화소를 읽을 수 있는 플랫폼인지다(Docs/Design/UiToolkit 25.8절 — Win64 참, Android·그 밖은
// 거짓). 거짓이면 창 호스트가 화면 색 서비스를 달지 않아 스포이드가 비활성이 된다.
ROCKS_PLATFORMWINDOW_API bool CanReadScreenPixels() noexcept;

// 지금 OS 커서 자리와 그 아래 화소다(UE FPlatformApplicationMisc::GetScreenPixelColor — Win64
// GetCursorPos + 화면 DC GetPixel). 읽지 못하면(데스크톱 밖·보안 데스크톱 — CLR_INVALID) NotReady,
// 지원하지 않는 플랫폼은 Unsupported다. 게임 lane에서 부른다.
//
// 사용 예:
//   auto pixel = platform::ReadScreenPixelUnderCursor();
//   if (pixel) { color = LinearColor::FromSRGB(pixel.Value().color); }
ROCKS_PLATFORMWINDOW_API Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept;

} // namespace rocks::platform
