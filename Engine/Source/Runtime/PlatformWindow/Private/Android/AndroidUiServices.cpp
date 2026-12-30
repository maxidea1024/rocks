// Android의 clipboard·drag 이미지·화면 화소 읽기다. Android backend는 아직 이 기능을 구현하지 않아
// Unsupported로 끝난다(동작하는 척하지 않는다 — Docs/Design/UiToolkit 7.2절 PW 항목). 소프트 키보드
// 텍스트 입력 문맥은 Android 단계다(19.2절).
#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/ScreenPixel.h>
#include <PlatformWindow/Window.h>

namespace rocks::platform {

Result<void> ReadClipboardText(String&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> WriteClipboardText(StringView) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 다른 앱 화면은 MediaProjection 권한이 있어야 읽는다 — 스포이드는 두지 않는다(25.8절).
bool CanReadScreenPixels() noexcept {
    return false;
}

Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept {
    return Result<ScreenPixel>::Failure(ErrorCode::Unsupported);
}

Result<UniquePtr<DragImage>> DragImage::Create(Allocator&, const Window&, IntVec2, IntVec2,
                                               Span<const uint8>, uint8) noexcept {
    return Result<UniquePtr<DragImage>>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform
