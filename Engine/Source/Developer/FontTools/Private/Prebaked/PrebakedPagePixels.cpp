#include "PrebakedPagePixels.h"

namespace rocks::prebaked_font {

namespace {

constexpr usize PageBytesPerPixel = 4;
constexpr uint32 FullValue = 255;

void WritePixel(uint8* pixel, Color color, uint8 alpha) noexcept {
    pixel[0] = color.r;
    pixel[1] = color.g;
    pixel[2] = color.b;
    pixel[3] = alpha;
}

// 글자의 덮임만 담은 페이지다.
struct CoveragePage {
    // 페이지 밖은 0이다.
    uint32 At(int32 x, int32 y) const noexcept {
        if (x < 0 || y < 0 || x >= size.width || y >= size.height) {
            return 0;
        }

        return values[static_cast<usize>(y) * static_cast<usize>(size.width) +
                      static_cast<usize>(x)];
    }

    Span<const uint8> values;
    CellSize size;
};

// 글자를 검은 그림자 위에 덮은 결과다. 단위는 1/255²다.
struct ShadowedPixel {
    uint32 glyph = 0;
    uint32 alpha = 0;
};

ShadowedPixel ShadowedAt(const CoveragePage& page, int32 x, int32 y) noexcept {
    const uint32 glyph = page.At(x, y);
    const uint32 shadow = page.At(x - 1, y - 1);
    return {glyph * FullValue, glyph * FullValue + (FullValue - glyph) * shadow};
}

// 색 가운데 글자의 몫만큼 어두워진 색이다. 셰이더가 선형에서 섞으므로 선형에서 셈한다.
Color Darken(const LinearColor& color, uint32 glyph, uint32 alpha) noexcept {
    const float share = static_cast<float>(glyph) / static_cast<float>(alpha);
    return LinearColor{color.r * share, color.g * share, color.b * share, 1.0f}.ToSRGB();
}

void WriteShadowedPage(const BakeSettings& settings, const CoveragePage& page,
                       uint8* output) noexcept {
    const Color full = settings.color.ToSRGB();
    for (int32 y = 0; y < page.size.height; ++y) {
        for (int32 x = 0; x < page.size.width; ++x, output += PageBytesPerPixel) {
            ShadowedPixel pixel = ShadowedAt(page, x, y);
            const uint8 alpha = static_cast<uint8>((pixel.alpha + FullValue / 2) / FullValue);
            if (pixel.alpha == 0) {
                // 보이지 않는 화소도 텍스처를 보간할 때 섞인다. 이웃의 색을 알파로 가중해 넣는다.
                for (int32 offsetY = -1; offsetY <= 1; ++offsetY) {
                    for (int32 offsetX = -1; offsetX <= 1; ++offsetX) {
                        const ShadowedPixel other = ShadowedAt(page, x + offsetX, y + offsetY);
                        pixel.glyph += other.glyph;
                        pixel.alpha += other.alpha;
                    }
                }
            }

            const bool onlyGlyph = pixel.glyph == pixel.alpha;
            WritePixel(output, onlyGlyph ? full : Darken(settings.color, pixel.glyph, pixel.alpha),
                       alpha);
        }
    }
}

} // namespace

Result<void> ComposePage(const BakeSettings& settings, Span<const GlyphCell> cells,
                         const PageLayout& layout, usize page, Array<uint8>& out) noexcept {
    const CellSize size = layout.pages[page];
    const usize width = static_cast<usize>(size.width);
    const usize pixelCount = width * static_cast<usize>(size.height);
    Array<uint8> coverage(out.GetAllocator());
    if (auto sized = coverage.TryResize(pixelCount); !sized) {
        return sized;
    }

    for (usize index = 0; index < cells.Size(); ++index) {
        const GlyphCell& cell = cells[index];
        const CellPlace& place = layout.places[index];
        if (cell.values.IsEmpty() || static_cast<usize>(place.page) != page) {
            continue;
        }

        // 여백은 padding의 절반이라 페이지와 이웃 칸을 벗어나지 않는다.
        const usize columns = static_cast<usize>(cell.width + 2 * settings.marginX);
        const usize rows = static_cast<usize>(cell.height + 2 * settings.marginY);
        const usize left = static_cast<usize>(place.x - settings.marginX);
        const usize top = static_cast<usize>(place.y - settings.marginY);
        for (usize row = 0; row < rows; ++row) {
            const uint8* source = cell.values.Data() + row * columns;
            uint8* target = coverage.Data() + (top + row) * width + left;
            for (usize column = 0; column < columns; ++column) {
                target[column] = source[column];
            }
        }
    }

    out.Clear();
    if (auto sized = out.TryResize(pixelCount * PageBytesPerPixel); !sized) {
        return sized;
    }

    if (settings.dropShadow) {
        WriteShadowedPage(settings, {coverage.View(), size}, out.Data());
        return Result<void>::Success();
    }

    const Color color = settings.alphaOnly ? Color(255, 255, 255) : settings.color.ToSRGB();
    for (usize index = 0; index < pixelCount; ++index) {
        WritePixel(out.Data() + index * PageBytesPerPixel, color, coverage[index]);
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font
