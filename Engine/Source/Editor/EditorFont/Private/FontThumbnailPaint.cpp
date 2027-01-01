#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontThumbnailPaint.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RasterCodec/RasterDecode.h>
#include <RasterCodec/RasterResize.h>
#include <Task/WorkerScheduler.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphRaster.h>
#include <TextLayout/TextShaper.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

// Docs/Design/Font 17.8절.
namespace rocks::editor {

namespace {

namespace font_thumbnail_paint_file {

// UE FontThumbnailRenderer의 크기다.
constexpr float NamePoints = 28.0f;
constexpr float NominalSize = 256.0f;
constexpr uint32 PixelBytes = 4;
constexpr uint32 Opaque = 255;

struct Canvas {
    raster::RasterImage& image;

    uint8* At(int32 x, int32 y) noexcept {
        const usize index = static_cast<usize>(y) * image.width + static_cast<usize>(x);
        return image.pixels.Data() + index * PixelBytes;
    }
};

Result<void> FillBlack(uint32 width, uint32 height, raster::RasterImage& out) noexcept {
    out.format = raster::PixelFormat::RGBA8;
    out.width = width;
    out.height = height;
    if (auto sized = out.pixels.TryResize(usize{width} * height * PixelBytes); !sized) {
        return sized;
    }

    for (usize index = 0; index < out.pixels.Size(); ++index) {
        out.pixels[index] = index % PixelBytes == PixelBytes - 1 ? static_cast<uint8>(Opaque) : 0;
    }

    return Result<void>::Success();
}

uint8 Over(uint32 source, uint32 alpha, uint32 below) noexcept {
    const uint32 kept = (below * (Opaque - alpha) + Opaque / 2) / Opaque;
    return static_cast<uint8>(math::Min(source + kept, Opaque));
}

// 비트맵의 화소 하나를 pixel에 섞는다. 흰 글자이므로 coverage는 그대로 premultiplied 흰색이다.
void BlendPixel(const text::GlyphBitmap& bitmap, usize index, uint8* pixel) noexcept {
    if (bitmap.content == text::FontAtlasContent::Alpha) {
        const uint32 coverage = bitmap.pixels[index];
        for (uint32 channel = 0; channel < 3; ++channel) {
            pixel[channel] = Over(coverage, coverage, pixel[channel]);
        }

        return;
    }

    // premultiplied BGRA다.
    const uint8* const source = bitmap.pixels.Data() + index * text::ColorBytesPerPixel;
    pixel[0] = Over(source[2], source[3], pixel[0]);
    pixel[1] = Over(source[1], source[3], pixel[1]);
    pixel[2] = Over(source[0], source[3], pixel[2]);
}

// pen은 기준선 위의 글리프 원점이다. 목표보다 작은 비트맵 글꼴은 bitmapRenderScale만큼 키운다.
void BlendGlyph(const text::GlyphBitmap& bitmap, int32 penX, int32 penY, Canvas& canvas) noexcept {
    const float scale = bitmap.bitmapRenderScale;
    const auto scaled = [scale](int32 value) noexcept {
        return math::RoundToInt32(static_cast<float>(value) * scale);
    };
    const int32 left = penX + scaled(bitmap.bearingX);
    const int32 top = penY - scaled(bitmap.bearingY);
    const int32 width = scaled(bitmap.width);
    const int32 height = scaled(bitmap.height);
    const int32 endX = math::Min(left + width, static_cast<int32>(canvas.image.width));
    const int32 endY = math::Min(top + height, static_cast<int32>(canvas.image.height));
    for (int32 y = math::Max(top, 0); y < endY; ++y) {
        const int32 row =
            math::Min(static_cast<int32>(static_cast<float>(y - top) / scale), bitmap.height - 1);
        for (int32 x = math::Max(left, 0); x < endX; ++x) {
            const int32 column = math::Min(static_cast<int32>(static_cast<float>(x - left) / scale),
                                           bitmap.width - 1);
            const usize index = static_cast<usize>(row) * static_cast<usize>(bitmap.width) +
                                static_cast<usize>(column);
            BlendPixel(bitmap, index, canvas.At(x, y));
        }
    }
}

// 이름 하나를 여러 face로 그리는 동안의 것이다.
struct NameLines {
    Allocator& allocator;
    text::FontFaceCache& faces;
    StringView name;
    // 그림의 크기에 맞춘 배율이다.
    float scale = 1.0f;
    bool rightToLeft = false;
    // 다음 줄의 위쪽이다.
    float top = 0.0f;
};

Result<void> DrawLine(NameLines& lines, const text::FontFaceDesc& face, Canvas& canvas) noexcept {
    // face 하나뿐인 조합이라 다른 글꼴로 넘어가지 않는다.
    const text::CompositeTypefaceEntry entry{.name = "Default", .face = face};
    auto font = text::ResolvedCompositeFont::TryCreate(
        lines.allocator, lines.faces,
        {.defaultTypeface = Span<const text::CompositeTypefaceEntry>(&entry, 1)});
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    const auto metrics = font.Value()->LineMetrics({}, NamePoints, lines.scale);
    if (!metrics) {
        return Result<void>::Failure(metrics.Error());
    }

    Array<text::ShapedGlyph> glyphs(lines.allocator);
    auto shaped = text::ShapeText(
        lines.faces.Backend(), *font.Value(), lines.name,
        {.size = NamePoints, .scale = lines.scale, .fallback = text::FontFallback::None}, glyphs);
    if (!shaped) {
        return shaped;
    }

    const float width = static_cast<float>(canvas.image.width);
    float pen = lines.rightToLeft ? width - text::MeasureWidth(glyphs.View()) : 0.0f;
    const float baseline = lines.top + metrics.Value().ascender;
    text::GlyphBitmap bitmap(lines.allocator);
    ErrorCode problem = ErrorCode::None;
    bool hasGlyph = false;
    for (const text::ShapedGlyph& glyph : glyphs) {
        const auto opened = lines.faces.Open(glyph.face);
        const auto drawn =
            opened ? opened.Value()->Rasterize(
                         {.glyphIndex = glyph.glyphIndex, .size = NamePoints, .scale = lines.scale},
                         bitmap)
                   : Result<void>::Failure(opened.Error());
        if (!drawn && drawn.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(drawn.Error());
        }

        // 손상된 글리프는 빼고 줄의 나머지를 그린다. 셰이핑이 준 폭도 0이다.
        hasGlyph = hasGlyph || drawn;
        problem = drawn ? problem : drawn.Error();
        if (drawn && bitmap.width > 0 && bitmap.height > 0) {
            BlendGlyph(bitmap, math::RoundToInt32(pen + glyph.offsetX),
                       math::RoundToInt32(baseline - glyph.offsetY), canvas);
        }

        pen += glyph.advance;
    }

    if (!hasGlyph && problem != ErrorCode::None) {
        return Result<void>::Failure(problem);
    }

    lines.top += metrics.Value().lineHeight;
    return Result<void>::Success();
}

// 알파의 진하기다. radius가 0이면 마스크이고, 아니면 거리장의 경계(0.5)를 한 화소 폭으로 자른다.
uint8 PageCoverage(uint8 alpha, float radius) noexcept {
    if (!(radius > 0.0f)) {
        return alpha;
    }

    const float distance = static_cast<float>(alpha) / static_cast<float>(Opaque) - 0.5f;
    const float coverage = math::Clamp(distance * 2.0f * radius + 0.5f, 0.0f, 1.0f);
    return static_cast<uint8>(math::RoundToInt32(coverage * static_cast<float>(Opaque)));
}

// 긴 변이 limit인 크기로 줄인 변이다. 1보다 작아지지 않는다.
uint32 ShrinkSide(uint32 side, uint32 longest, uint32 limit) noexcept {
    const uint64 scaled = (uint64{side} * limit + longest / 2) / longest;
    return scaled > 0 ? static_cast<uint32>(scaled) : 1;
}

} // namespace font_thumbnail_paint_file

} // namespace

using namespace font_thumbnail_paint_file;

Result<void> PaintFontNames(Allocator& allocator, StringView name,
                            Span<const text::FontFaceDesc> faces, uint32 size,
                            const WorkerTaskContext* context, raster::RasterImage& out) noexcept {
    if (name.IsEmpty() || faces.IsEmpty() || size == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        return Result<void>::Failure(backend.Error());
    }

    auto cache = text::FontFaceCache::TryCreate(allocator, Move(backend.Value()));
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    NameLines lines{.allocator = allocator,
                    .faces = *cache.Value(),
                    .name = name,
                    .scale = static_cast<float>(size) / NominalSize};
    Array<text::BidiRun> runs(allocator);
    auto direction = lines.faces.Backend().ResolveBidi(name, text::TextBaseDirection::Auto, runs,
                                                       lines.rightToLeft);
    if (!direction) {
        return direction;
    }

    if (auto filled = FillBlack(size, size, out); !filled) {
        return filled;
    }

    Canvas canvas{.image = out};
    ErrorCode problem = ErrorCode::None;
    bool hasLine = false;
    for (const text::FontFaceDesc& face : faces) {
        if (context != nullptr && context->IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        if (lines.top >= static_cast<float>(size)) {
            break;
        }

        auto drawn = DrawLine(lines, face, canvas);
        if (!drawn && drawn.Error() == ErrorCode::OutOfMemory) {
            return drawn;
        }

        hasLine = hasLine || drawn;
        problem = drawn ? problem : drawn.Error();
    }

    return hasLine ? Result<void>::Success() : Result<void>::Failure(problem);
}

Result<void> PaintFontPage(Allocator& allocator, const FontPageShape& shape,
                           Span<const uint8> pixels, float distanceFieldRadius, uint32 maxSize,
                           raster::RasterImage& out) noexcept {
    if (maxSize == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    raster::RasterImage page(allocator);
    if (auto converted = ConvertFontPageToRgba8(shape, pixels, page.pixels); !converted) {
        return converted;
    }

    page.format = raster::PixelFormat::RGBA8;
    page.width = shape.width;
    page.height = shape.height;
    for (usize index = 0; index < page.pixels.Size(); index += PixelBytes) {
        uint8* const pixel = page.pixels.Data() + index;
        const uint8 coverage = PageCoverage(pixel[3], distanceFieldRadius);
        pixel[0] = coverage;
        pixel[1] = coverage;
        pixel[2] = coverage;
        pixel[3] = static_cast<uint8>(Opaque);
    }

    const uint32 longest = math::Max(page.width, page.height);
    if (longest <= maxSize) {
        out.format = page.format;
        out.width = page.width;
        out.height = page.height;
        out.pixels.Clear();
        return out.pixels.TryAppend(page.pixels.View());
    }

    const raster::RasterRegion whole{.x = 0, .y = 0, .width = page.width, .height = page.height};
    return raster::ShrinkRgba8(page, whole, ShrinkSide(page.width, longest, maxSize),
                               ShrinkSide(page.height, longest, maxSize), allocator, out);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
