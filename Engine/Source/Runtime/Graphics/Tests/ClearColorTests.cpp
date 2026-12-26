#include <Base/InitializerList.h>
#include <Graphics/DeviceTypes.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 장치에 넘기는 clear 값의 시험이다(Docs/Design/RenderTargetTexture.ko.md 5.1절). 정수 형식은
// 백엔드의 float → 정수 바꾸기에 맡기지 않는다.
using namespace rocks;
using namespace rocks::graphics;

namespace clear_color_tests_file {

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr float Infinite = platform::PlatformMath::Infinity<float>();

bool IsColor(const ClearColor& color, float r, float g, float b, float a) noexcept {
    return color.r == r && color.g == g && color.b == b && color.a == a;
}

TEST(ClearColor_KeepsFloatFormats) {
    const ClearColor color{-1.5f, 0.25f, 300.0f, 2.0f};
    for (const PixelFormat format : {PixelFormat::RGBA8Unorm, PixelFormat::RGBA8UnormSrgb,
                                     PixelFormat::RGBA16Float, PixelFormat::Unknown}) {
        CHECK(IsColor(ResolveClearColor(format, color), -1.5f, 0.25f, 300.0f, 2.0f));
    }
}

// 0 쪽으로 버리고, 형식의 범위로 자르고, NaN은 0이다.
TEST(ClearColor_ResolvesUnsignedIntegers) {
    CHECK(IsColor(ResolveClearColor(PixelFormat::RGBA8Uint, {300.7f, -3.0f, NotANumber, 7.9f}),
                  255.0f, 0.0f, 0.0f, 7.0f));
    CHECK(IsColor(ResolveClearColor(PixelFormat::RG16Uint, {65535.5f, 65534.5f, 70000.0f, -0.5f}),
                  65535.0f, 65534.0f, 65535.0f, 0.0f));
    // float이 나타내는 2^32 아래의 가장 큰 정수다.
    CHECK(IsColor(ResolveClearColor(PixelFormat::R32Uint, {5.0e9f, Infinite, -Infinite, 70000.0f}),
                  4294967040.0f, 4294967040.0f, 0.0f, 70000.0f));
}

TEST(ClearColor_ResolvesSignedIntegers) {
    CHECK(IsColor(ResolveClearColor(PixelFormat::R8Sint, {127.9f, 128.0f, -128.9f, -129.0f}),
                  127.0f, 127.0f, -128.0f, -128.0f));
    CHECK(IsColor(ResolveClearColor(PixelFormat::R16Sint, {40000.0f, -40000.0f, -7.9f, NotANumber}),
                  32767.0f, -32768.0f, -7.0f, 0.0f));
    CHECK(IsColor(ResolveClearColor(PixelFormat::R32Sint, {3.0e9f, -3.0e9f, Infinite, -Infinite}),
                  2147483520.0f, -2147483648.0f, 2147483520.0f, -2147483648.0f));
}

} // namespace clear_color_tests_file
