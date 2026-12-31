#include "../FontToolsLog.h"
#include "PrebakedCharacterSet.h"
#include "PrebakedGlyphCells.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <RasterCodec/RasterDistanceField.h>

namespace rocks::prebaked_font {

namespace {

// 거리장 하나를 재는 격자의 상한이다. 화소당 24 byte를 쓰므로 가장 클 때 약 800MB다.
constexpr int64 MaxDistanceGridPixels = int64{32} << 20;
constexpr uint8 FullCoverage = 255;
constexpr float CoverageScale = 1.0f / 255.0f;

// 기준선 위의 펜에서 잰 화소 상자다. 아래가 양수이고 right·bottom은 들지 않는다.
struct PixelBox {
    int64 left = 0;
    int64 top = 0;
    int64 right = 0;
    int64 bottom = 0;

    bool IsEmpty() const noexcept {
        return right <= left || bottom <= top;
    }

    void Include(const PixelBox& other) noexcept {
        if (other.IsEmpty()) {
            return;
        }

        if (IsEmpty()) {
            *this = other;
            return;
        }

        left = math::Min(left, other.left);
        top = math::Min(top, other.top);
        right = math::Max(right, other.right);
        bottom = math::Max(bottom, other.bottom);
    }
};

int64 FloorDivide(int64 value, int64 divisor) noexcept {
    const int64 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

int64 CeilDivide(int64 value, int64 divisor) noexcept {
    return -FloorDivide(-value, divisor);
}

int64 RoundedPixels(float value) noexcept {
    return static_cast<int64>(math::Round(value));
}

PixelBox InkBox(const text::GlyphBitmap& bitmap) noexcept {
    for (const uint8 value : bitmap.pixels) {
        if (value != 0) {
            const int64 left = bitmap.bearingX;
            const int64 top = -int64{bitmap.bearingY};
            return {left, top, left + bitmap.width, top + bitmap.height};
        }
    }

    return {};
}

} // namespace

GlyphCellBuilder::GlyphCellBuilder(Allocator& allocator, const BakeSettings& settings) noexcept
    : allocator_(allocator), settings_(settings), cells_(allocator), missing_(allocator),
      coverage_(allocator), distances_(allocator) {
}

Result<void> GlyphCellBuilder::Begin(const text::FontBakeMetrics& metrics) noexcept {
    // 크게 그린 거리장의 값도 줄인 화소로 바꾼다.
    const float shrink = 1.0f / static_cast<float>(settings_.scale);
    metrics_.ascent = static_cast<int32>(math::Round(metrics.ascender * shrink));
    metrics_.descent = metrics.descender * shrink;
    metrics_.leading = metrics.lineGap * shrink;
    underline_.thickness = math::Max(int64{1}, RoundedPixels(metrics.underlineThickness * shrink));
    underline_.top = RoundedPixels(metrics.underlineCenter * shrink -
                                   static_cast<float>(underline_.thickness) * 0.5f);
    return Result<void>::Success();
}

Result<void> GlyphCellBuilder::Add(const text::BakedGlyph& glyph,
                                   text::GlyphBitmap& bitmap) noexcept {
    GlyphCell cell(allocator_);
    if (glyph.isMissingGlyph || glyph.codePoint == MissingCharacter) {
        // 잉크가 있는 첫째를 쓴다. 글꼴의 U+007F가 .notdef보다 먼저 온다.
        if (missing_.hasInk) {
            return Result<void>::Success();
        }

        if (auto built = Build(MissingCharacter, glyph.advance, bitmap, cell); !built) {
            return built;
        }

        if (cell.hasInk) {
            missing_ = Move(cell);
        }

        return Result<void>::Success();
    }

    if (auto built = Build(glyph.codePoint, glyph.advance, bitmap, cell); !built) {
        return built;
    }

    ++bakedCount_;
    return cells_.TryPushBack(Move(cell));
}

Result<void> GlyphCellBuilder::Finish() noexcept {
    if (!missing_.hasInk) {
        text::GlyphBitmap box(allocator_);
        float advance = 0.0f;
        if (auto made = MakeMissingBox(box, advance); !made) {
            return made;
        }

        if (auto built = Build(MissingCharacter, advance, box, missing_); !built) {
            return built;
        }
    }

    usize position = 0;
    while (position < cells_.Size() && cells_[position].codePoint < MissingCharacter) {
        ++position;
    }

    return cells_.TryInsert(Move(missing_), position);
}

Result<void> GlyphCellBuilder::Build(uint32 codePoint, float advance,
                                     const text::GlyphBitmap& bitmap, GlyphCell& cell) noexcept {
    ROCKS_ASSERT(bitmap.content == text::FontAtlasContent::Alpha);
    ROCKS_ASSERT(bitmap.pixels.Size() ==
                 static_cast<usize>(bitmap.width) * static_cast<usize>(bitmap.height));
    cell.codePoint = codePoint;
    if (settings_.distanceField) {
        cell.advance = advance / static_cast<float>(settings_.scale);
        return BuildDistanceField(bitmap, cell);
    }

    // 화소 사이에 놓이면 배율 1에서도 흐려진다.
    cell.advance = math::Round(advance);
    return BuildMask(bitmap, cell);
}

int64 GlyphCellBuilder::UnderlineRight(const GlyphCell& cell) const noexcept {
    // 이웃 글자의 띠와 이어지는 자리다.
    const float kerning = static_cast<float>(math::Max(settings_.kerning, 0));
    return static_cast<int64>(math::Ceil(cell.advance + kerning));
}

Result<void> GlyphCellBuilder::Place(int64 left, int64 top, int64 right, int64 bottom,
                                     GlyphCell& cell) noexcept {
    left -= settings_.extendBox.left;
    top -= settings_.extendBox.top;
    right += settings_.extendBox.right;
    bottom += settings_.extendBox.bottom;
    const int64 gridWidth = right - left + 2 * int64{settings_.marginX};
    const int64 gridHeight = bottom - top + 2 * int64{settings_.marginY};
    if (gridWidth > MaxPagePixels || gridHeight > MaxPagePixels ||
        gridWidth * gridHeight > MaxPagePixels - pixelCount_) {
        Log::Error(LogFontTools,
                   "The glyphs up to U+{CodePoint:04X} need more than {Maximum} pixels; bake fewer "
                   "characters or use a smaller height",
                   cell.codePoint, MaxPagePixels);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    pixelCount_ += gridWidth * gridHeight;
    cell.width = static_cast<int32>(right - left);
    cell.height = static_cast<int32>(bottom - top);
    cell.horizontalOffset = static_cast<int32>(left);
    cell.verticalOffset = static_cast<int32>(metrics_.ascent + top);
    return cell.values.TryResize(static_cast<usize>(gridWidth * gridHeight));
}

Result<void> GlyphCellBuilder::BuildMask(const text::GlyphBitmap& bitmap,
                                         GlyphCell& cell) noexcept {
    const PixelBox ink = InkBox(bitmap);
    cell.hasInk = !ink.IsEmpty();
    PixelBox band;
    if (settings_.underline) {
        band = {0, underline_.top, UnderlineRight(cell), underline_.top + underline_.thickness};
    }

    PixelBox box = ink;
    box.Include(band);
    if (box.IsEmpty()) {
        return Result<void>::Success();
    }

    // 그림자는 오른쪽과 아래로 1 화소 옮긴 글자다.
    const int64 shadow = settings_.dropShadow ? 1 : 0;
    if (auto placed = Place(box.left, box.top, box.right + shadow, box.bottom + shadow, cell);
        !placed) {
        return placed;
    }

    const int64 originX = cell.horizontalOffset;
    const int64 originY = int64{cell.verticalOffset} - metrics_.ascent;
    const auto at = [&](int64 x, int64 y) noexcept -> uint8& {
        return cell.values[static_cast<usize>((y - originY) * cell.width + (x - originX))];
    };
    if (cell.hasInk) {
        const uint8* source = bitmap.pixels.Data();
        for (int64 y = ink.top; y < ink.bottom; ++y) {
            for (int64 x = ink.left; x < ink.right; ++x) {
                at(x, y) = *source++;
            }
        }
    }

    for (int64 y = band.top; y < band.bottom; ++y) {
        for (int64 x = band.left; x < band.right; ++x) {
            at(x, y) = FullCoverage;
        }
    }

    return Result<void>::Success();
}

Result<void> GlyphCellBuilder::BuildDistanceField(const text::GlyphBitmap& bitmap,
                                                  GlyphCell& cell) noexcept {
    const int64 scale = settings_.scale;
    const PixelBox ink = InkBox(bitmap);
    cell.hasInk = !ink.IsEmpty();
    // 큰 그림에서 글자와 밑줄이 차지하는 상자다.
    PixelBox box = ink;
    const int64 bandTop = underline_.top * scale;
    const int64 bandBottom = bandTop + underline_.thickness * scale;
    const bool hasBand = settings_.underline && UnderlineRight(cell) > 0;
    if (hasBand) {
        box.Include({0, bandTop, UnderlineRight(cell) * scale, bandBottom});
    }

    if (box.IsEmpty()) {
        return Result<void>::Success();
    }

    // 배율의 배수로 넓히고 1 화소를 더한다. 그러지 않으면 배율에 딱 맞는 변에서 값이 0.5로 끝나
    // 매끄러운 바깥 절반이 사라진다.
    if (auto placed =
            Place(FloorDivide(box.left, scale) - 1, FloorDivide(box.top, scale) - 1,
                  CeilDivide(box.right, scale) + 1, CeilDivide(box.bottom, scale) + 1, cell);
        !placed) {
        return placed;
    }

    const int64 columns = cell.width + 2 * int64{settings_.marginX};
    const int64 rows = cell.height + 2 * int64{settings_.marginY};
    // 격자 밖은 빈 곳으로 재므로 띠가 격자의 끝에서 끊긴다. 그 끝이 값에 닿지 않을 만큼 좌우로
    // 더 잰다. 띠의 안쪽 깊이는 두께의 반까지이고 값은 반경에서 잘린다.
    const float reach =
        math::Min(static_cast<float>(underline_.thickness) * 0.5f, settings_.distanceFieldRadius);
    const int64 side = hasBand ? static_cast<int64>(math::Ceil(reach)) + 1 : 0;
    const int64 gridWidth = (columns + 2 * side) * scale;
    const int64 gridHeight = rows * scale;
    const int64 maximumSide = raster::MaxDistanceFieldDimension;
    if (gridWidth > maximumSide || gridHeight > maximumSide ||
        gridWidth * gridHeight > MaxDistanceGridPixels) {
        Log::Error(LogFontTools,
                   "The distance field of U+{CodePoint:04X} needs a {Width}x{Height} grid, which "
                   "is too large; use a smaller distanceFieldScale, extendBox or padding",
                   cell.codePoint, gridWidth, gridHeight);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize gridSize = static_cast<usize>(gridWidth * gridHeight);
    coverage_.Clear();
    if (auto sized = coverage_.TryResize(gridSize); !sized) {
        return sized;
    }

    if (auto sized = distances_.TryResize(gridSize); !sized) {
        return sized;
    }

    const int64 originX = (int64{cell.horizontalOffset} - settings_.marginX - side) * scale;
    const int64 originY =
        (int64{cell.verticalOffset} - metrics_.ascent - settings_.marginY) * scale;
    if (cell.hasInk) {
        const uint8* source = bitmap.pixels.Data();
        for (int64 y = ink.top; y < ink.bottom; ++y) {
            float* row = coverage_.Data() + (y - originY) * gridWidth;
            for (int64 x = ink.left; x < ink.right; ++x) {
                row[x - originX] = static_cast<float>(*source++) * CoverageScale;
            }
        }
    }

    if (hasBand) {
        // 격자 끝까지 잇는다. 글자마다 띠의 끝이 있으면 그 자리가 이음매로 보인다.
        for (int64 y = bandTop; y < bandBottom; ++y) {
            float* row = coverage_.Data() + (y - originY) * gridWidth;
            for (int64 x = 0; x < gridWidth; ++x) {
                row[x] = 1.0f;
            }
        }
    }

    if (auto measured =
            raster::BuildSignedDistanceField(coverage_.View(), static_cast<uint32>(gridWidth),
                                             static_cast<uint32>(gridHeight), distances_.View());
        !measured) {
        return measured;
    }

    // 줄인 화소의 중심은 큰 화소 넷이 만나는 점이다(배율이 짝수다).
    const float perPixel = 0.5f / (settings_.distanceFieldRadius * static_cast<float>(scale));
    const int64 half = scale / 2;
    uint8* output = cell.values.Data();
    for (int64 row = 0; row < rows; ++row) {
        const float* below = distances_.Data() + (row * scale + half) * gridWidth + half;
        const float* above = below - gridWidth;
        for (int64 column = 0; column < columns; ++column) {
            const int64 x = (side + column) * scale;
            const float distance = (above[x - 1] + above[x] + below[x - 1] + below[x]) * 0.25f;
            const float value = math::Clamp(0.5f - distance * perPixel, 0.0f, 1.0f);
            *output++ = static_cast<uint8>(value * 255.0f + 0.5f);
        }
    }

    return Result<void>::Success();
}

Result<void> GlyphCellBuilder::MakeMissingBox(text::GlyphBitmap& bitmap,
                                              float& advance) const noexcept {
    // 글꼴 높이의 반 폭, 7할 높이인 네모다. 기준선 위에 선다.
    const int32 height = settings_.height;
    const int32 line = math::Max(1, (height + 8) / 16) * settings_.scale;
    bitmap.width = math::Max(3, (height + 1) / 2) * settings_.scale;
    bitmap.height = math::Max(3, (height * 7 + 5) / 10) * settings_.scale;
    bitmap.bearingX = line;
    bitmap.bearingY = bitmap.height;
    advance = static_cast<float>(bitmap.width + 2 * line);
    if (auto sized = bitmap.pixels.TryResize(static_cast<usize>(bitmap.width) *
                                             static_cast<usize>(bitmap.height));
        !sized) {
        return sized;
    }

    uint8* value = bitmap.pixels.Data();
    for (int32 y = 0; y < bitmap.height; ++y) {
        const bool edgeRow = y < line || y >= bitmap.height - line;
        for (int32 x = 0; x < bitmap.width; ++x) {
            const bool edge = edgeRow || x < line || x >= bitmap.width - line;
            *value++ = edge ? FullCoverage : uint8{0};
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font
