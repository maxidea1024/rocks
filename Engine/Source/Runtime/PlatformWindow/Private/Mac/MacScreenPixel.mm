#include <PlatformWindow/ScreenPixel.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#include <ScreenCaptureKit/ScreenCaptureKit.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

#include <dispatch/dispatch.h>

// macOS 화면 화소 읽기다(Docs/Design/UiToolkit 25.8절 — 스포이드). 옛 CGDisplayCreateImage 계열은
// macOS 15에서 없어져 ScreenCaptureKit(SCScreenshotManager captureImageInRect, macOS 15.2+)으로
// 커서 아래 한 점을 찍는다. 화면 기록 권한이 없으면 읽지 않는다(권한 창을 띄우지 않도록 미리 묻기만
// 한다). 위치는 Windows처럼 데스크톱 좌표다(주 화면 왼쪽 위 원점, 주 화면 배율의 픽셀).
namespace rocks::platform {

namespace {

constexpr uint8 OpaqueAlpha = 255;
constexpr long CaptureTimeoutNanoseconds = 500 * 1000 * 1000;

bool HasCaptureAccess() noexcept {
    if (@available(macOS 15.2, *)) {
        return CGPreflightScreenCaptureAccess();
    }

    return false;
}

// 주 화면(원점 화면)의 배율이다.
double PrimaryScale() noexcept {
    NSArray<NSScreen*>* screens = [NSScreen screens];
    return [screens count] != 0 ? [[screens objectAtIndex:0] backingScaleFactor] : 1.0;
}

} // namespace

bool CanReadScreenPixels() noexcept {
    return HasCaptureAccess();
}

Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept {
    if (!HasCaptureAccess()) {
        return Result<ScreenPixel>::Failure(ErrorCode::Unsupported);
    }

    // CGEvent 위치는 주 화면 왼쪽 위 원점의 point다.
    CGEventRef event = CGEventCreate(nullptr);
    if (event == nullptr) {
        return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
    }

    const CGPoint cursor = CGEventGetLocation(event);
    CFRelease(event);
    __block Color color;
    __block bool read = false;
    if (@available(macOS 15.2, *)) {
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [SCScreenshotManager
            captureImageInRect:CGRectMake(floor(cursor.x), floor(cursor.y), 1.0, 1.0)
             completionHandler:^(CGImageRef image, NSError* error) {
               if (image != nullptr && error == nil) {
                   uint8 pixel[4] = {};
                   CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                   CGContextRef context =
                       CGBitmapContextCreate(pixel, 1, 1, 8, 4, space,
                                             static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
                                                 static_cast<uint32_t>(kCGBitmapByteOrder32Big));
                   if (context != nullptr) {
                       CGContextDrawImage(context, CGRectMake(0, 0, 1, 1), image);
                       CGContextRelease(context);
                       color = Color(pixel[0], pixel[1], pixel[2], OpaqueAlpha);
                       read = true;
                   }

                   CGColorSpaceRelease(space);
               }

               dispatch_semaphore_signal(done);
             }];
        const long waited = dispatch_semaphore_wait(
            done, dispatch_time(DISPATCH_TIME_NOW, CaptureTimeoutNanoseconds));
        dispatch_release(done);
        if (waited != 0) {
            // 완료 처리기가 아직 돌 수 있으므로 __block 값은 그대로 두고 실패만 돌려준다.
            return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
        }
    }

    if (!read) {
        return Result<ScreenPixel>::Failure(ErrorCode::NotReady);
    }

    const double scale = PrimaryScale();
    ScreenPixel pixel;
    pixel.position = {static_cast<int32>(cursor.x * scale), static_cast<int32>(cursor.y * scale)};
    pixel.color = color;
    return Result<ScreenPixel>::Success(pixel);
}

} // namespace rocks::platform
