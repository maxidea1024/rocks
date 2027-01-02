#include "PaintBlendSelfTest.h"

#include "DemoCapture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogPaintBlendSelfTest{"UiDemo.PaintBlendSelfTest"};

enum PaintBlendFailure : int {
    PaintBlendSetupFailed = 318,
    PaintBlendPixelsFailed = 319
};

constexpr usize RgbaBytes = 4;
constexpr usize RgbChannels = 3;
constexpr float ByteMax = 255.0f;
// 그림과 대상의 8비트 저장이 한 번씩 반올림한다.
constexpr int32 ByteTolerance = 2;
constexpr uint32 PictureExtent = 8;
constexpr Color PictureColor{0x90, 0x30, 0xC0, 0x99};
// 한 채널 그림의 값이다.
constexpr uint8 ChannelValue = 0x60;
constexpr Color TintColor{0xE0, 0xFF, 0xA0, 0xC0};
// 알파가 1이 아니라야 대상 알파를 그대로 두는 것과 덮는 것이 갈린다.
constexpr Color BackdropColor{0x50, 0x70, 0x40, 0x80};
// 칸 하나가 섞는 방법 하나(열)와 그리는 모양 하나(행)다.
constexpr uint32 CellPixels = 8;
constexpr uint32 BoardWidth = CellPixels * PaintBlendCount;
// 삼각형 둘이 맞닿는 대각선을 피한 화소다.
constexpr uint32 SampleX = 5;
constexpr uint32 SampleY = 2;

enum class BlendShape : uint8 {
    Solid,
    Picture,
    GammaPicture,
    // R이 덮임률인 텍스처와 회색 그림이다.
    CoveragePicture,
    GrayPicture,
    Mesh,
    Count
};
constexpr uint32 ShapeCount = static_cast<uint32>(BlendShape::Count);
constexpr uint32 BoardHeight = CellPixels * ShapeCount;
constexpr StringView ShapeNames[] = {"solid box",    "textured box",  "render target box",
                                     "coverage box", "grayscale box", "textured triangles"};
constexpr StringView BlendNames[] = {"Translucent", "Opaque",         "Additive",
                                     "Modulate",    "AlphaComposite", "AlphaHoldout"};
static_assert(sizeof(ShapeNames) / sizeof(ShapeNames[0]) == ShapeCount);
static_assert(sizeof(BlendNames) / sizeof(BlendNames[0]) == PaintBlendCount);

struct BlendPictures {
    UiTextureId color;
    // color와 같은 그림인 감마 렌더 타깃이다.
    UiTextureId gamma;
    UiTextureId coverage;
    UiTextureId gray;
};

struct ColorPair {
    float color = 0.0f;
    float alpha = 0.0f;
};

// 문서의 식이다. c는 그림 색 × 정점 색, a는 그 알파, v는 정점 알파이고 모두 대상 공간의 값이다.
ColorPair BlendOf(PaintBlend blend, float c, float a, float v, ColorPair under) noexcept {
    const float covered = a + under.alpha * (1.0f - a);
    switch (blend) {
    case PaintBlend::Translucent:
        return {c * a + under.color * (1.0f - a), covered};
    case PaintBlend::Opaque:
        return {c * v + under.color * (1.0f - v), v + under.alpha * (1.0f - v)};
    case PaintBlend::Additive:
        return {c * a + under.color, under.alpha};
    case PaintBlend::Modulate:
        return {under.color * (1.0f - a + c * a), under.alpha};
    case PaintBlend::AlphaComposite:
        return {c * v + under.color * (1.0f - a), covered};
    case PaintBlend::AlphaHoldout:
        return {under.color * (1.0f - a), under.alpha * (1.0f - a)};
    }

    return {};
}

float ByteOf(Color color, usize channel) noexcept {
    return static_cast<float>(channel == 0 ? color.r : channel == 1 ? color.g : color.b) / ByteMax;
}

float LinearOf(LinearColor color, usize channel) noexcept {
    return channel == 0 ? color.r : channel == 1 ? color.g : color.b;
}

// shape가 읽는 텍스처의 선형 색이다.
LinearColor PictureOf(BlendShape shape) noexcept {
    constexpr float Channel = static_cast<float>(ChannelValue) / ByteMax;
    switch (shape) {
    case BlendShape::Picture:
    case BlendShape::GammaPicture:
    case BlendShape::Mesh:
        return LinearColor::FromSRGB(PictureColor);
    case BlendShape::CoveragePicture:
        return {1, 1, 1, Channel};
    case BlendShape::GrayPicture:
        return {Channel, Channel, Channel, 1};
    case BlendShape::Solid:
    case BlendShape::Count:
        break;
    }

    return {1, 1, 1, 1};
}

// 한 칸에 보여야 하는 byte들이다(R, G, B, A).
void ExpectedOf(PaintBlend blend, BlendShape shape, bool gammaTarget,
                int32 (&out)[RgbaBytes]) noexcept {
    const LinearColor tint = LinearColor::FromSRGB(TintColor);
    const LinearColor picture = PictureOf(shape);
    const LinearColor source = {tint.r * picture.r, tint.g * picture.g, tint.b * picture.b,
                                tint.a * picture.a};

    const float underAlpha = static_cast<float>(BackdropColor.a) / ByteMax;
    LinearColor mixed;
    float* const channels[] = {&mixed.r, &mixed.g, &mixed.b};
    float alpha = 0.0f;
    for (usize channel = 0; channel < RgbChannels; ++channel) {
        const float c = gammaTarget ? ByteOf(source.ToSRGB(), channel) : LinearOf(source, channel);
        const float under = gammaTarget ? ByteOf(BackdropColor, channel)
                                        : LinearOf(LinearColor::FromSRGB(BackdropColor), channel);
        const ColorPair result = BlendOf(blend, c, source.a, tint.a, {under, underAlpha});
        *channels[channel] = math::Clamp(result.color, 0.0f, 1.0f);
        alpha = result.alpha;
    }

    const Color encoded = mixed.ToSRGB();
    for (usize channel = 0; channel < RgbChannels; ++channel) {
        const float value = gammaTarget ? *channels[channel] : ByteOf(encoded, channel);
        out[channel] = static_cast<int32>(math::Round(value * ByteMax));
    }

    out[RgbChannels] = static_cast<int32>(math::Round(math::Clamp(alpha, 0.0f, 1.0f) * ByteMax));
}

Geometry CellOf(uint32 column, uint32 row) noexcept {
    constexpr float Cell = static_cast<float>(CellPixels);
    return Geometry::Root({Cell, Cell}, {1, 0, 0, 1, static_cast<float>(column) * Cell,
                                         static_cast<float>(row) * Cell});
}

Result<void> RecordCell(PaintList& list, BlendShape shape, PaintBlend blend,
                        const BlendPictures& pictures) noexcept {
    const Geometry geometry = CellOf(static_cast<uint32>(blend), static_cast<uint32>(shape));
    const LinearColor tint = LinearColor::FromSRGB(TintColor);
    if (shape == BlendShape::Mesh) {
        constexpr float Cell = static_cast<float>(CellPixels);
        const PaintPoint corners[] = {{{0, 0}, tint, {0, 0}},       {{Cell, 0}, tint, {1, 0}},
                                      {{Cell, Cell}, tint, {1, 1}}, {{0, 0}, tint, {0, 0}},
                                      {{Cell, Cell}, tint, {1, 1}}, {{0, Cell}, tint, {0, 1}}};
        return list.TryAddMesh(geometry, corners, {.resource = pictures.color, .blend = blend}, 0);
    }

    PaintBox box;
    box.geometry = geometry;
    box.color = tint;
    box.blend = blend;
    box.resource = shape == BlendShape::Picture           ? pictures.color
                   : shape == BlendShape::GammaPicture    ? pictures.gamma
                   : shape == BlendShape::CoveragePicture ? pictures.coverage
                   : shape == BlendShape::GrayPicture     ? pictures.gray
                                                          : NoUiTexture;
    return list.TryAddBox(box);
}

int FailSetup(StringView step) noexcept {
    Log::Error(LogPaintBlendSelfTest, "Paint blend self-test failed: {Step}", step);
    return PaintBlendSetupFailed;
}

int CheckBoard(Span<const uint8> rgba, bool gammaTarget) noexcept {
    for (uint32 row = 0; row < ShapeCount; ++row) {
        for (uint32 column = 0; column < PaintBlendCount; ++column) {
            int32 expected[RgbaBytes];
            ExpectedOf(static_cast<PaintBlend>(column), static_cast<BlendShape>(row), gammaTarget,
                       expected);
            const usize pixel = static_cast<usize>(row * CellPixels + SampleY) * BoardWidth +
                                column * CellPixels + SampleX;
            for (usize channel = 0; channel < RgbaBytes; ++channel) {
                const auto actual = static_cast<int32>(rgba[pixel * RgbaBytes + channel]);
                if (math::Abs(actual - expected[channel]) > ByteTolerance) {
                    Log::Error(LogPaintBlendSelfTest,
                               "Paint blend self-test failed: {Blend} of a {Shape} on a {Target} "
                               "target, channel {Channel} shows {Actual}, expected {Expected}",
                               BlendNames[column], ShapeNames[row],
                               gammaTarget ? StringView("gamma") : StringView("linear"),
                               static_cast<uint32>(channel), actual, expected[channel]);
                    return PaintBlendPixelsFailed;
                }
            }
        }
    }

    return 0;
}

// 판 하나를 그리고 본다.
int CheckTarget(Allocator& allocator, UiRenderer& renderer, const BlendPictures& pictures,
                bool gammaTarget) noexcept {
    PaintList list(allocator);
    for (uint32 row = 0; row < ShapeCount; ++row) {
        for (uint32 column = 0; column < PaintBlendCount; ++column) {
            if (!RecordCell(list, static_cast<BlendShape>(row), static_cast<PaintBlend>(column),
                            pictures)) {
                return FailSetup("recording the board");
            }
        }
    }

    auto target = renderer.CreateRenderTarget(BoardWidth, BoardHeight, UiTextureSampling::Image,
                                              gammaTarget ? UiTargetBlendSpace::Gamma
                                                          : UiTargetBlendSpace::Linear);
    if (!target) {
        return FailSetup("creating the board target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    if (!batch.Build(list) ||
        !DrawAndCapture(renderer, buffer, target.Value(), BoardWidth, BoardHeight,
                        LinearColor::FromSRGB(BackdropColor), batch, rgba) ||
        rgba.Size() != static_cast<usize>(BoardWidth) * BoardHeight * RgbaBytes) {
        return FailSetup("drawing the board");
    }

    return CheckBoard(rgba.View(), gammaTarget);
}

Result<UiTextureId> MakeBlendPicture(Allocator& allocator, UiRenderer& renderer) noexcept {
    Array<uint8> pixels(allocator);
    const uint8 bytes[RgbaBytes] = {PictureColor.r, PictureColor.g, PictureColor.b, PictureColor.a};
    for (uint32 pixel = 0; pixel < PictureExtent * PictureExtent; ++pixel) {
        if (auto added = pixels.TryAppend(bytes); !added) {
            return Result<UiTextureId>::Failure(added.Error());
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
        if (auto added = pixels.TryPushBack(ChannelValue); !added) {
            return Result<UiTextureId>::Failure(added.Error());
        }
    }

    return renderer.CreateTexture({.width = PictureExtent,
                                   .height = PictureExtent,
                                   .format = UiTextureFormat::R8,
                                   .sampling = sampling},
                                  pixels.View());
}

} // namespace

int VerifyPaintBlendPixels(Allocator& allocator, UiRenderer& renderer) noexcept {
    auto picture = MakeBlendPicture(allocator, renderer);
    if (!picture) {
        return FailSetup("creating the picture");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(picture.Value());
    };
    auto gammaPicture =
        renderer.CreateRenderTarget(PictureExtent, PictureExtent, UiTextureSampling::Image);
    if (!gammaPicture) {
        return FailSetup("creating the picture target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(gammaPicture.Value());
    };
    auto coverage = MakeChannelPicture(allocator, renderer, UiTextureSampling::Mask);
    auto gray = MakeChannelPicture(allocator, renderer, UiTextureSampling::Grayscale);
    ROCKS_ON_SCOPE_EXIT {
        for (const Result<UiTextureId>* made : {&coverage, &gray}) {
            if (*made) {
                renderer.ReleaseTexture(made->Value());
            }
        }
    };
    if (!coverage || !gray) {
        return FailSetup("creating the single channel pictures");
    }

    // 바탕색만 칠하면 같은 그림이다.
    PaintList empty(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    if (!batch.Build(empty) ||
        !DrawAndCapture(renderer, buffer, gammaPicture.Value(), PictureExtent, PictureExtent,
                        LinearColor::FromSRGB(PictureColor), batch, rgba)) {
        return FailSetup("filling the picture target");
    }

    const BlendPictures pictures{picture.Value(), gammaPicture.Value(), coverage.Value(),
                                 gray.Value()};
    for (const bool gammaTarget : {true, false}) {
        if (const int checked = CheckTarget(allocator, renderer, pictures, gammaTarget);
            checked != 0) {
            return checked;
        }
    }

    return 0;
}

} // namespace rocks::ui
