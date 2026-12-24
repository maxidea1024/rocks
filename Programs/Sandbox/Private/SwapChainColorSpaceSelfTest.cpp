#include "SwapChainColorSpaceSelfTest.h"

#include "SelfTestEnvironment.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>
#include <PlatformWindow/Window.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 창과 스왑체인의 한 변, 크기를 바꾼 뒤의 한 변이다.
constexpr uint32 Size = 32;
constexpr uint32 ResizedSize = 24;
// 8 bit sRGB 0.5(선형)의 부호 188과 10 bit 0.5의 부호 512에서 받는 오차다.
constexpr float SrgbTolerance = 1.5f / 255.0f;
constexpr float Hdr10Tolerance = 1.5f / 1023.0f;
constexpr float SrgbHalf = 188.0f / 255.0f;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s swap chain color space: %s\n", backendName, what);
    }
}

const char* NameOf(SwapChainColorSpace colorSpace) noexcept {
    switch (colorSpace) {
    case SwapChainColorSpace::Hdr10:
        return "HDR10";
    case SwapChainColorSpace::ScRgb:
        return "scRGB";
    case SwapChainColorSpace::Srgb:
        break;
    }

    return "sRGB";
}

struct Pixel {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

// 첫 픽셀을 버퍼에 저장된 부호 그대로(sRGB는 곡선을 풀지 않는다) 읽는다.
Pixel DecodeFirst(SwapChainColorSpace colorSpace, const Array<uint8>& bytes) noexcept {
    if (colorSpace == SwapChainColorSpace::Hdr10) {
        uint32 packed = 0;
        platform::MemoryCopy(&packed, bytes.Data(), sizeof(packed));
        return {static_cast<float>(packed & 1023u) / 1023.0f,
                static_cast<float>((packed >> 10) & 1023u) / 1023.0f,
                static_cast<float>((packed >> 20) & 1023u) / 1023.0f};
    }

    if (colorSpace == SwapChainColorSpace::ScRgb) {
        uint16 half[4] = {};
        platform::MemoryCopy(half, bytes.Data(), sizeof(half));
        return {platform::PlatformMath::HalfToFloat(half[0]),
                platform::PlatformMath::HalfToFloat(half[1]),
                platform::PlatformMath::HalfToFloat(half[2])};
    }

    return {static_cast<float>(bytes[0]) / 255.0f, static_cast<float>(bytes[1]) / 255.0f,
            static_cast<float>(bytes[2]) / 255.0f};
}

// clear 하나로 끝나는 프레임을 그리고 백버퍼를 같은 형식의 텍스처로 캡처해 첫 픽셀을 읽는다.
bool ClearAndRead(Device& device, Allocator& allocator, SwapChainHandle swapChain,
                  SwapChainColorSpace colorSpace, uint32 size, const ClearColor& clear,
                  Pixel& pixel) noexcept {
    TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.format = SwapChainFormat(colorSpace);
    desc.usage = TextureUsage::RenderTarget;
    auto capture = device.CreateTexture(desc, {});
    if (!capture) {
        return false;
    }

    auto frame = device.BeginFrame(swapChain, clear);
    const bool copied = frame.IsOk() && frame.Value()->CopyPassTarget(capture.Value()).IsOk();
    const bool ended = frame.IsOk() && device.EndFrame().IsOk();
    Array<uint8> bytes(allocator);
    const bool read =
        copied && ended &&
        bytes.TryResize(static_cast<usize>(PixelFormatImageBytes(desc.format, size, size)))
            .IsOk() &&
        device.ReadPixels(capture.Value(), bytes.View()).IsOk();
    device.Retire(capture.Value());
    if (read) {
        pixel = DecodeFirst(colorSpace, bytes);
    }

    return read;
}

bool Near(const Pixel& actual, const Pixel& expected, float tolerance) noexcept {
    const bool same = math::Abs(actual.r - expected.r) <= tolerance &&
                      math::Abs(actual.g - expected.g) <= tolerance &&
                      math::Abs(actual.b - expected.b) <= tolerance;
    if (!same) {
        printf("    pixel is (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f)\n",
               static_cast<double>(actual.r), static_cast<double>(actual.g),
               static_cast<double>(actual.b), static_cast<double>(expected.r),
               static_cast<double>(expected.g), static_cast<double>(expected.b));
    }

    return same;
}

// colorSpace로 그린 백버퍼의 값이 그 형식의 값인지 본다.
bool DrawsColorSpace(Device& device, Allocator& allocator, SwapChainHandle swapChain,
                     SwapChainColorSpace colorSpace, uint32 size) noexcept {
    Pixel pixel;
    if (colorSpace == SwapChainColorSpace::ScRgb) {
        // 160 nit(2.0)와 sRGB 밖의 색(음수)이 그대로 남는다.
        return ClearAndRead(device, allocator, swapChain, colorSpace, size,
                            {2.0f, -0.25f, 0.5f, 1.0f}, pixel) &&
               Near(pixel, {2.0f, -0.25f, 0.5f}, 0.0f);
    }

    if (colorSpace == SwapChainColorSpace::Hdr10) {
        // 셰이더가 쓴 PQ 신호가 그대로 저장된다.
        return ClearAndRead(device, allocator, swapChain, colorSpace, size,
                            {0.5f, 0.25f, 1.0f, 1.0f}, pixel) &&
               Near(pixel, {0.5f, 0.25f, 1.0f}, Hdr10Tolerance);
    }

    // 쓸 때 sRGB 곡선으로 부호화한다.
    return ClearAndRead(device, allocator, swapChain, colorSpace, size, {0.5f, 0.0f, 1.0f, 1.0f},
                        pixel) &&
           Near(pixel, {SrgbHalf, 0.0f, 1.0f}, SrgbTolerance);
}

void CheckDisplay(Device& device, SwapChainHandle swapChain) noexcept {
    auto queried = device.QuerySwapChainDisplay(swapChain);
    if (!queried) {
        // 끊긴 데스크톱 세션에는 화면이 없다.
        Check(queried.Error() == ErrorCode::NotFound, "display query");
        printf("  %s swap chain display: the window is on no display\n", backendName);
        return;
    }

    const SwapChainDisplay& display = queried.Value();
    Check(display.minNits >= 0.0f && display.maxNits > display.minNits &&
              display.maxFullFrameNits > 0.0f,
          "display luminance is usable");
    bool primaries = true;
    for (const float* chromaticity : {display.red, display.green, display.blue, display.white}) {
        primaries = primaries && chromaticity[0] > 0.0f && chromaticity[1] > 0.0f &&
                    chromaticity[0] + chromaticity[1] <= 1.0f;
    }

    Check(primaries, "display primaries are chromaticities");
    printf("  %s swap chain display: HDR %s, %.4f to %.0f nits, full frame %.0f nits\n",
           backendName, display.hdr ? "on" : "off", static_cast<double>(display.minNits),
           static_cast<double>(display.maxNits), static_cast<double>(display.maxFullFrameNits));
}

} // namespace

uint32 RunSwapChainColorSpaceChecks(const char* name, Device& device,
                                    Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    if (const char* reason = WindowPresentUnavailableReason(device)) {
        printf("  [NOT RUN] %s swap chain color space (%s)\n", name, reason);
        return failures;
    }

    platform::WindowDesc windowDesc;
    windowDesc.title = "Rocks swap chain color space self-test";
    windowDesc.width = Size;
    windowDesc.height = Size;
    windowDesc.resizable = false;
    windowDesc.visible = false;
    auto window = platform::Window::Create(allocator, windowDesc);
    if (!window) {
        printf("  [NOT RUN] %s swap chain color space (window unavailable)\n", name);
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    const platform::NativeWindowHandle native = window.Value()->NativeHandle();
    SwapChainDesc desc;
    desc.surface.window = native.window;
    desc.surface.instance = native.instance;
    desc.width = Size;
    desc.height = Size;
    desc.vsync = false;
    auto created = device.CreateSwapChain(desc);
    Check(created.IsOk(), "swap chain creation");
    if (!created) {
        return failures;
    }

    const SwapChainHandle swapChain = created.Value();
    CheckDisplay(device, swapChain);
    Check(DrawsColorSpace(device, allocator, swapChain, SwapChainColorSpace::Srgb, Size),
          "an sRGB back buffer encodes the clear color");
    Check(device.SetSwapChainColorSpace(swapChain, static_cast<SwapChainColorSpace>(200)).Error() ==
              ErrorCode::InvalidArgument,
          "an unknown color space is rejected");

    SwapChainColorSpace current = SwapChainColorSpace::Srgb;
    for (const SwapChainColorSpace colorSpace :
         {SwapChainColorSpace::Hdr10, SwapChainColorSpace::ScRgb}) {
        auto changed = device.SetSwapChainColorSpace(swapChain, colorSpace);
        if (!changed) {
            Check(changed.Error() == ErrorCode::Unsupported,
                  "a refused color space is reported as unsupported");
            Check(DrawsColorSpace(device, allocator, swapChain, current, Size),
                  "a refused color space keeps the previous one");
            printf("  %s swap chain color space: %s is not accepted on this display\n", name,
                   NameOf(colorSpace));
            continue;
        }

        current = colorSpace;
        Check(DrawsColorSpace(device, allocator, swapChain, colorSpace, Size),
              "the back buffer stores the values of its color space");
        Check(device.ResizeSwapChain(swapChain, ResizedSize, ResizedSize).IsOk() &&
                  DrawsColorSpace(device, allocator, swapChain, colorSpace, ResizedSize) &&
                  device.ResizeSwapChain(swapChain, Size, Size).IsOk(),
              "a resize keeps the color space");
        printf("  %s swap chain color space: %s presents\n", name, NameOf(colorSpace));
    }

    Check(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Srgb).IsOk() &&
              DrawsColorSpace(device, allocator, swapChain, SwapChainColorSpace::Srgb, Size),
          "the swap chain returns to sRGB");
    device.Retire(swapChain);
    Check(device.WaitIdle().IsOk(), "wait idle");
    Check(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Srgb).Error() ==
                  ErrorCode::StaleHandle &&
              device.QuerySwapChainDisplay(swapChain).Error() == ErrorCode::StaleHandle,
          "a retired swap chain is stale");
    const uint64 validationErrors = device.ValidationErrorCount() - validationBefore;
    Check(validationErrors == 0, "validation errors are zero");
    return failures;
}

} // namespace sandbox
