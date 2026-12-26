#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/RenderTargetPixels.h>

// 읽어 온 render target byte를 선형 색으로 푸는 시험이다(Docs/Design/RenderTargetTexture.ko.md
// 5.5절).
using namespace rocks;
using graphics::PixelFormat;

namespace render_target_pixels_tests_file {

// 값들을 이은 픽셀 하나를 푼다.
template <class T, usize Count>
LinearColor Decode(PixelFormat format, const T (&values)[Count]) noexcept {
    uint8 bytes[sizeof(values)] = {};
    platform::MemoryCopy(bytes, values, sizeof(values));
    LinearColor color(-1.0f, -1.0f, -1.0f, -1.0f);
    CHECK(RenderTargetToLinear(format, bytes, Span<LinearColor>(&color, 1)));
    return color;
}

bool IsColor(const LinearColor& color, float r, float g, float b, float a) noexcept {
    return color.r == r && color.g == g && color.b == b && color.a == a;
}

// 형식마다: 있는 채널은 저장한 값이고 없는 채널은 셰이더가 읽는 값(0, 0, 1)이다.
TEST(WorldIntegration_RenderTargetToLinearFormats) {
    const uint8 bytes[4] = {255, 0, 51, 102};
    CHECK(IsColor(Decode(PixelFormat::R8Unorm, {bytes[0]}), 1.0f, 0.0f, 0.0f, 1.0f));
    CHECK(IsColor(Decode(PixelFormat::RG8Unorm, {bytes[1], bytes[0]}), 0.0f, 1.0f, 0.0f, 1.0f));
    CHECK(IsColor(Decode(PixelFormat::RGBA8Unorm, bytes), 1.0f, 0.0f, 51.0f / 255.0f,
                  102.0f / 255.0f));
    const LinearColor decoded = Decode(PixelFormat::RGBA8UnormSrgb, bytes);
    const LinearColor expected = LinearColor::FromSRGB(Color(255, 0, 51, 102));
    CHECK(IsColor(decoded, expected.r, expected.g, expected.b, expected.a));
    CHECK(decoded.b < 0.05f && decoded.a == 102.0f / 255.0f);

    const uint32 packed[1] = {1023u | (0u << 10) | (341u << 20) | (2u << 30)};
    CHECK(IsColor(Decode(PixelFormat::RGB10A2Unorm, packed), 1.0f, 0.0f, 341.0f / 1023.0f,
                  2.0f / 3.0f));

    const uint16 halves[4] = {Float16::FromFloat(-2.0f).bits, Float16::FromFloat(0.5f).bits,
                              Float16::FromFloat(1024.0f).bits, Float16::FromFloat(0.0f).bits};
    CHECK(IsColor(Decode(PixelFormat::R16Float, {halves[0]}), -2.0f, 0.0f, 0.0f, 1.0f));
    CHECK(IsColor(Decode(PixelFormat::RG16Float, {halves[0], halves[1]}), -2.0f, 0.5f, 0.0f, 1.0f));
    CHECK(IsColor(Decode(PixelFormat::RGBA16Float, halves), -2.0f, 0.5f, 1024.0f, 0.0f));

    const float floats[4] = {1.0e10f, -0.1f, 3.0f, 0.25f};
    CHECK(IsColor(Decode(PixelFormat::R32Float, {floats[0]}), 1.0e10f, 0.0f, 0.0f, 1.0f));
    CHECK(IsColor(Decode(PixelFormat::RG32Float, {floats[0], floats[1]}), 1.0e10f, -0.1f, 0.0f,
                  1.0f));
    CHECK(IsColor(Decode(PixelFormat::RGBA32Float, floats), 1.0e10f, -0.1f, 3.0f, 0.25f));
}

// render target의 형식은 정수 둘을 빼고 모두 푼다. 픽셀 수가 다르면 거절하고 out을 쓰지 않는다.
TEST(WorldIntegration_RenderTargetToLinearErrors) {
    constexpr usize MaxPixelBytes = 16;
    constexpr usize Pixels = 3;
    const uint8 bytes[MaxPixelBytes * Pixels] = {};
    LinearColor colors[Pixels] = {};
    for (uint8 value = 0; value <= static_cast<uint8>(RenderTargetTextureFormat::R32Uint);
         ++value) {
        const auto target = static_cast<RenderTargetTextureFormat>(value);
        const PixelFormat format = RenderTargetPixelFormat(target);
        const usize pixel = graphics::GetPixelFormatInfo(format).blockBytes;
        const auto decode = [&](usize size, usize count) noexcept {
            return RenderTargetToLinear(format, Span<const uint8>(bytes, size),
                                        Span<LinearColor>(colors, count))
                .Error();
        };
        if (IsIntegerRenderTargetFormat(target)) {
            CHECK(decode(pixel * Pixels, Pixels) == ErrorCode::Unsupported);
            continue;
        }

        CHECK(decode(pixel * Pixels, Pixels) == ErrorCode::None);
        CHECK(decode(0, 0) == ErrorCode::None);
        CHECK(decode(pixel * Pixels, Pixels - 1) == ErrorCode::InvalidArgument);
        CHECK(decode(pixel * 2, Pixels) == ErrorCode::InvalidArgument);
        if (pixel > 1) {
            CHECK(decode(pixel * Pixels - 1, Pixels) == ErrorCode::InvalidArgument);
        }
    }

    CHECK(RenderTargetToLinear(PixelFormat::BC1Unorm, bytes, colors).Error() ==
          ErrorCode::Unsupported);
}

} // namespace render_target_pixels_tests_file
