#include <PlatformWindow/ScreenPixel.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

constexpr uint8 OpaqueAlpha = 255;

} // namespace

bool CanReadScreenPixels() noexcept {
    return true;
}

Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
    }

    // 화면 전체 DC다(가상 화면 좌표 — 여러 모니터 포함).
    HDC screen = GetDC(nullptr);
    if (!screen) {
        return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
    }

    const COLORREF value = GetPixel(screen, cursor.x, cursor.y);
    ReleaseDC(nullptr, screen);
    if (value == CLR_INVALID) {
        return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
    }

    ScreenPixel pixel;
    pixel.position = {static_cast<int32>(cursor.x), static_cast<int32>(cursor.y)};
    pixel.color = Color(GetRValue(value), GetGValue(value), GetBValue(value), OpaqueAlpha);
    return Result<ScreenPixel>::Success(pixel);
}

} // namespace rocks::platform
