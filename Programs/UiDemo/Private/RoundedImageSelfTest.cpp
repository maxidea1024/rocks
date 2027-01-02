#include "RoundedImageSelfTest.h"

#include "DemoCapture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRoundedImageSelfTest{"UiDemo.RoundedImageSelfTest"};
constexpr int RoundedImagePixelsFailed = 309;
constexpr usize RgbaBytes = 4;
constexpr usize RgbChannels = 3;
// 8비트 저장 한 번의 반올림이다.
constexpr int32 ByteTolerance = 1;
// 왼쪽 반과 오른쪽 반의 색이 다른 정사각형 그림이다(중간 값이라 부호화를 빠뜨리면 드러난다).
constexpr uint32 PictureExtent = 16;
constexpr Color LeftColor{0x90, 0x30, 0x20, 0xFF};
constexpr Color RightColor{0x20, 0x50, 0xA0, 0xFF};
constexpr Color ClearColor{0x60, 0x60, 0x60, 0xFF};
// 64×64 대상의 (8, 8)에 48×48·반경 12 상자를 놓는다.
constexpr uint32 TargetExtent = 64;
constexpr float BoxOffset = 8.0f;
constexpr float BoxExtent = 48.0f;
constexpr float BoxRadius = 12.0f;
constexpr uint32 LeftColumn = 16;
constexpr uint32 RightColumn = 48;
constexpr uint32 MiddleRow = 32;
// 상자의 왼쪽 위 화소다(둥근 모서리 밖).
constexpr uint32 CornerPixel = 9;

struct RoundedImageCase {
    StringView name;
    Box2<float> uv{{0.0f, 0.0f}, {1.0f, 1.0f}};
    bool mirror = false;
    Color left{};
    Color right{};
};

constexpr RoundedImageCase Cases[] = {
    {.name = "whole picture", .left = LeftColor, .right = RightColor},
    {.name = "mirrored picture", .mirror = true, .left = RightColor, .right = LeftColor},
    // 가운데를 피한 왼쪽 반의 안쪽이다(이웃 색을 섞지 않는다).
    {.name = "part of the picture",
     .uv = {{0.0f, 0.0f}, {0.4f, 1.0f}},
     .left = LeftColor,
     .right = LeftColor}};

// 한 채널 그림의 왼쪽 반과 오른쪽 반이다.
constexpr uint8 LeftChannel = 0xFF;
constexpr uint8 RightChannel = 0x00;

bool ShowsColor(Span<const uint8> rgba, uint32 x, uint32 y, Color expected, StringView test,
                StringView place) noexcept {
    const usize offset = (static_cast<usize>(y) * TargetExtent + x) * RgbaBytes;
    const uint8 channels[RgbChannels] = {expected.r, expected.g, expected.b};
    for (usize channel = 0; channel < RgbChannels; ++channel) {
        const auto actual = static_cast<int32>(rgba[offset + channel]);
        if (math::Abs(actual - static_cast<int32>(channels[channel])) > ByteTolerance) {
            Log::Error(LogRoundedImageSelfTest,
                       "Rounded image pixel self-test failed: {Case}, {Place} channel {Channel} "
                       "shows {Actual}, expected {Expected}",
                       test, place, static_cast<uint32>(channel), actual,
                       static_cast<int32>(channels[channel]));
            return false;
        }
    }

    return true;
}

int Fail(StringView step) noexcept {
    Log::Error(LogRoundedImageSelfTest, "Rounded image pixel self-test failed: {Step}", step);
    return RoundedImagePixelsFailed;
}

Result<UiTextureId> MakePicture(Allocator& allocator, UiRenderer& renderer) noexcept {
    Array<uint8> pixels(allocator);
    for (uint32 y = 0; y < PictureExtent; ++y) {
        for (uint32 x = 0; x < PictureExtent; ++x) {
            const Color color = x < PictureExtent / 2 ? LeftColor : RightColor;
            const uint8 bytes[RgbaBytes] = {color.r, color.g, color.b, color.a};
            if (auto added = pixels.TryAppend(bytes); !added) {
                return Result<UiTextureId>::Failure(added.Error());
            }
        }
    }

    UiTextureDesc desc;
    desc.width = PictureExtent;
    desc.height = PictureExtent;
    return renderer.CreateTexture(desc, pixels.View());
}

Result<UiTextureId> MakeChannelPicture(Allocator& allocator, UiRenderer& renderer,
                                       UiTextureSampling sampling) noexcept {
    Array<uint8> pixels(allocator);
    for (uint32 pixel = 0; pixel < PictureExtent * PictureExtent; ++pixel) {
        const bool left = pixel % PictureExtent < PictureExtent / 2;
        if (auto added = pixels.TryPushBack(left ? LeftChannel : RightChannel); !added) {
            return Result<UiTextureId>::Failure(added.Error());
        }
    }

    return renderer.CreateTexture({.width = PictureExtent,
                                   .height = PictureExtent,
                                   .format = UiTextureFormat::R8,
                                   .sampling = sampling},
                                  pixels.View());
}

// picture를 test대로 그려 네 자리를 본다.
int CheckCase(Allocator& allocator, UiRenderer& renderer, UiTextureId picture,
              const RoundedImageCase& test) noexcept {
    Brush brush = Brush::RoundedBox(LinearColor{1, 1, 1, 1}, BoxRadius);
    brush.resource = picture;
    brush.uv = test.uv;
    brush.mirrorX = test.mirror;
    PaintList list(allocator);
    DrawBatch batch(allocator);
    if (!list.TryAddBrush(
            Geometry::Root({BoxExtent, BoxExtent}, {1, 0, 0, 1, BoxOffset, BoxOffset}), brush,
            LinearColor{1, 1, 1, 1}, 0) ||
        !batch.Build(list)) {
        return Fail("recording the box");
    }

    auto target = renderer.CreateRenderTarget(TargetExtent, TargetExtent, UiTextureSampling::Image);
    if (!target) {
        return Fail("creating the target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    if (!DrawAndCapture(renderer, buffer, target.Value(), TargetExtent, TargetExtent,
                        LinearColor::FromSRGB(ClearColor), batch, rgba) ||
        rgba.Size() != static_cast<usize>(TargetExtent) * TargetExtent * RgbaBytes) {
        return Fail("drawing the box");
    }

    const Span<const uint8> pixels = rgba.View();
    const bool shown =
        ShowsColor(pixels, LeftColumn, MiddleRow, test.left, test.name, "the left side") &&
        ShowsColor(pixels, RightColumn, MiddleRow, test.right, test.name, "the right side") &&
        ShowsColor(pixels, CornerPixel, CornerPixel, ClearColor, test.name, "the corner") &&
        ShowsColor(pixels, 0, 0, ClearColor, test.name, "outside the box");
    return shown ? 0 : RoundedImagePixelsFailed;
}

} // namespace

int VerifyRoundedImagePixels(Allocator& allocator, UiRenderer& renderer) noexcept {
    auto picture = MakePicture(allocator, renderer);
    if (!picture) {
        return Fail("creating the picture");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(picture.Value());
    };
    for (const RoundedImageCase& test : Cases) {
        if (const int checked = CheckCase(allocator, renderer, picture.Value(), test);
            checked != 0) {
            return checked;
        }
    }

    // 덮임률 0은 바탕이 보이고, 회색 그림의 0은 검정이다.
    for (const bool gray : {false, true}) {
        auto channel = MakeChannelPicture(
            allocator, renderer, gray ? UiTextureSampling::Grayscale : UiTextureSampling::Mask);
        if (!channel) {
            return Fail("creating the single channel picture");
        }

        const int checked =
            CheckCase(allocator, renderer, channel.Value(),
                      {.name = gray ? StringView("grayscale picture") : StringView("coverage"),
                       .left = {0xFF, 0xFF, 0xFF, 0xFF},
                       .right = gray ? Color{0, 0, 0, 0xFF} : ClearColor});
        renderer.ReleaseTexture(channel.Value());
        if (checked != 0) {
            return checked;
        }
    }

    // 감마 렌더 타깃에 옮긴 같은 그림도 원래 값으로 보인다(UI_SOURCE의 Gamma).
    auto copy = renderer.CreateRenderTarget(PictureExtent, PictureExtent, UiTextureSampling::Image);
    if (!copy) {
        return Fail("creating the picture target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(copy.Value());
    };
    PaintList list(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    PaintBox whole{
        Geometry::Root({static_cast<float>(PictureExtent), static_cast<float>(PictureExtent)}, {}),
        {1, 1, 1, 1},
        0};
    whole.resource = picture.Value();
    if (!list.TryAddBox(whole) || !batch.Build(list) ||
        !DrawAndCapture(renderer, buffer, copy.Value(), PictureExtent, PictureExtent,
                        LinearColor{0, 0, 0, 1}, batch, rgba)) {
        return Fail("copying the picture to a target");
    }

    return CheckCase(allocator, renderer, copy.Value(),
                     {.name = "render target picture", .left = LeftColor, .right = RightColor});
}

} // namespace rocks::ui
