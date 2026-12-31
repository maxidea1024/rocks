#include "../Private/Prebaked/PrebakedCharacterSet.h"
#include "../Private/Prebaked/PrebakedGlyphCells.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace prebaked_glyph_cells_tests_file {

// 구운 글리프로 칸을 만드는 것이다(Docs/Design/Font 16.6·16.7절). 글리프는 손으로 만든다.

namespace {

using namespace rocks::prebaked_font;

// 기준선이 줄 위에서 11화소이고 밑줄이 기준선 아래 1–2화소인 줄이다.
constexpr text::FontBakeMetrics LineOfEleven{
    .ascender = 10.6f,
    .descender = 3.25f,
    .lineGap = 0.5f,
    .underlineCenter = 1.6f,
    .underlineThickness = 0.3f,
};

struct Glyph {
    float advance = 0.0f;
    int32 width = 0;
    int32 height = 0;
    int32 bearingX = 0;
    int32 bearingY = 0;
    // 모든 화소의 값이다.
    uint8 value = 255;
};

struct CellRig {
    CellRig() noexcept : builder(allocator, settings) {
    }

    ErrorCode Begin(text::FontBakeMetrics metrics = LineOfEleven) noexcept {
        const float scale = static_cast<float>(settings.scale);
        metrics.ascender *= scale;
        metrics.descender *= scale;
        metrics.lineGap *= scale;
        metrics.underlineCenter *= scale;
        metrics.underlineThickness *= scale;
        auto begun = builder.Begin(metrics);
        return begun ? ErrorCode::None : begun.Error();
    }

    ErrorCode Add(uint32 codePoint, const Glyph& glyph, bool isMissingGlyph = false) noexcept {
        text::GlyphBitmap bitmap(allocator);
        bitmap.width = glyph.width;
        bitmap.height = glyph.height;
        bitmap.bearingX = glyph.bearingX;
        bitmap.bearingY = glyph.bearingY;
        const usize count = static_cast<usize>(glyph.width) * static_cast<usize>(glyph.height);
        if (!bitmap.pixels.TryResize(count)) {
            return ErrorCode::OutOfMemory;
        }

        for (uint8& pixel : bitmap.pixels) {
            pixel = glyph.value;
        }

        text::BakedGlyph baked;
        baked.codePoint = codePoint;
        baked.isMissingGlyph = isMissingGlyph;
        baked.advance = glyph.advance;
        auto added = builder.Add(baked, bitmap);
        return added ? ErrorCode::None : added.Error();
    }

    const GlyphCell* Find(uint32 codePoint) noexcept {
        for (const GlyphCell& cell : builder.Cells()) {
            if (cell.codePoint == codePoint) {
                return &cell;
            }
        }

        return nullptr;
    }

    // 펜에서 x, 줄 위쪽에서 y인 화소의 값이다. 칸 밖이면 0이다.
    uint8 At(const GlyphCell& cell, int32 x, int32 y) const noexcept {
        const int32 columns = cell.width + 2 * settings.marginX;
        const int32 rows = cell.height + 2 * settings.marginY;
        const int32 column = x - cell.horizontalOffset + settings.marginX;
        const int32 row = y - cell.verticalOffset + settings.marginY;
        return column < 0 || row < 0 || column >= columns || row >= rows
                   ? uint8{0}
                   : cell.values[static_cast<usize>(row * columns + column)];
    }

    SystemAllocator allocator;
    BakeSettings settings;
    GlyphCellBuilder builder;
};

bool IsBox(const GlyphCell& cell, int32 x, int32 y, int32 width, int32 height) noexcept {
    return cell.horizontalOffset == x && cell.verticalOffset == y && cell.width == width &&
           cell.height == height;
}

// 배율 8, 반경 4화소인 거리장 설정이다.
void UseDistanceField(BakeSettings& settings) noexcept {
    settings.distanceField = true;
    settings.alphaOnly = true;
    settings.height = 32;
    settings.scale = 8;
    settings.marginX = 2;
    settings.marginY = 2;
    settings.distanceFieldRadius = 4.0f;
}

} // namespace

TEST(PrebakedGlyphCells_Mask) {
    CellRig rig;
    REQUIRE(rig.Begin() == ErrorCode::None);
    CHECK(rig.builder.Metrics().ascent == 11 && rig.builder.Metrics().descent == 3.25f &&
          rig.builder.Metrics().leading == 0.5f);
    // 왼쪽으로 1화소 넘친 글자다. 칸은 잉크의 크기이고 폭은 따로다.
    REQUIRE(rig.Add('A', {5.4f, 2, 3, -1, 8, 90}) == ErrorCode::None);
    const GlyphCell* cell = rig.Find('A');
    REQUIRE(cell != nullptr);
    CHECK(IsBox(*cell, -1, 3, 2, 3) && cell->advance == 5.0f && cell->hasInk &&
          cell->values.Size() == 6);
    for (const uint8 value : cell->values) {
        CHECK(value == 90);
    }

    // 잉크가 없으면 자리를 쓰지 않는다. 화소가 모두 0인 비트맵도 같다.
    rig.settings.extendBox.left = 4;
    rig.settings.dropShadow = true;
    REQUIRE(rig.Add(' ', {3.6f}) == ErrorCode::None &&
            rig.Add('B', {3.0f, 2, 2, 0, 2, 0}) == ErrorCode::None);
    for (const uint32 codePoint : {uint32{' '}, uint32{'B'}}) {
        const GlyphCell* blank = rig.Find(codePoint);
        REQUIRE(blank != nullptr);
        CHECK(IsBox(*blank, 0, 0, 0, 0) && !blank->hasInk && blank->values.IsEmpty());
    }

    CHECK(rig.Find(' ')->advance == 4.0f && rig.builder.BakedCount() == 3);
}

// 칸을 넓혀도 글자가 밀리지 않는다(UE의 결함). 그림자는 오른쪽과 아래로 1화소다.
TEST(PrebakedGlyphCells_ExtendBoxKeepsTheGlyph) {
    CellRig rig;
    rig.settings.dropShadow = true;
    rig.settings.extendBox.left = 2;
    rig.settings.extendBox.top = 3;
    rig.settings.extendBox.right = 4;
    rig.settings.extendBox.bottom = 5;
    REQUIRE(rig.Begin() == ErrorCode::None);
    REQUIRE(rig.Add('A', {5.0f, 2, 3, 1, 8}) == ErrorCode::None);
    const GlyphCell* cell = rig.Find('A');
    REQUIRE(cell != nullptr);
    CHECK(IsBox(*cell, -1, 0, 2 + 1 + 6, 3 + 1 + 8));
    for (int32 y = 0; y < 12; ++y) {
        for (int32 x = -1; x < 8; ++x) {
            const bool ink = x >= 1 && x < 3 && y >= 3 && y < 6;
            CHECK(rig.At(*cell, x, y) == (ink ? 255 : 0));
        }
    }
}

// 밑줄은 다음 글자까지 이어지고 공백에도 있다.
TEST(PrebakedGlyphCells_Underline) {
    struct Row {
        int32 kerning;
        int32 right;
    };
    for (const Row& row : {Row{0, 5}, Row{2, 7}, Row{-3, 5}}) {
        CellRig rig;
        rig.settings.underline = true;
        rig.settings.kerning = row.kerning;
        REQUIRE(rig.Begin() == ErrorCode::None);
        // 합성 굵게처럼 폭이 소수여도 정수로 반올림한 폭과 띠가 맞는다.
        REQUIRE(rig.Add('A', {5.4f, 2, 8, -1, 8}) == ErrorCode::None &&
                rig.Add(' ', {5.0f}) == ErrorCode::None);
        const GlyphCell* letter = rig.Find('A');
        const GlyphCell* space = rig.Find(' ');
        REQUIRE(letter != nullptr && space != nullptr);
        // 기준선(11) 아래 1화소에서 두께 1이다.
        CHECK(IsBox(*space, 0, 12, row.right, 1) && !space->hasInk);
        CHECK(IsBox(*letter, -1, 3, row.right + 1, 10) && letter->hasInk);
        for (int32 x = 0; x < row.right; ++x) {
            CHECK(rig.At(*space, x, 12) == 255 && rig.At(*letter, x, 12) == 255 &&
                  rig.At(*letter, x, 11) == 0);
        }

        CHECK(rig.At(*letter, -1, 12) == 0 && rig.At(*letter, 0, 5) == 255);
    }
}

// 없는 문자의 칸은 U+007F, .notdef, 네모 가운데 잉크가 있는 첫째다.
TEST(PrebakedGlyphCells_MissingCharacter) {
    struct Row {
        bool deleteHasInk;
        bool notdefHasInk;
        int32 width;
        int32 height;
    };
    for (const Row& row : {Row{true, true, 2, 2}, Row{true, false, 2, 2}, Row{false, true, 3, 3},
                           Row{false, false, 8, 11}}) {
        CellRig rig;
        REQUIRE(rig.Begin() == ErrorCode::None);
        const int32 deleteSide = row.deleteHasInk ? 2 : 0;
        const int32 notdefSide = row.notdefHasInk ? 3 : 0;
        REQUIRE(rig.Add('A', {5.0f, 1, 1, 0, 1}) == ErrorCode::None &&
                rig.Add(MissingCharacter, {5.0f, deleteSide, deleteSide, 0, 2}) ==
                    ErrorCode::None &&
                rig.Add(0xE000, {5.0f, 1, 1, 0, 1}) == ErrorCode::None &&
                rig.Add(MissingCharacter, {6.0f, notdefSide, notdefSide, 0, 3}, true) ==
                    ErrorCode::None);
        CHECK(rig.builder.BakedCount() == 2);
        REQUIRE(rig.builder.Finish());
        const Array<GlyphCell>& cells = rig.builder.Cells();
        REQUIRE(cells.Size() == 3);
        CHECK(cells[0].codePoint == 'A' && cells[1].codePoint == MissingCharacter &&
              cells[2].codePoint == 0xE000);
        CHECK(cells[1].width == row.width && cells[1].height == row.height && cells[1].hasInk);
    }

    // 높이 16의 네모다: 폭 8, 높이 11, 선과 좌우 여백 1.
    CellRig rig;
    REQUIRE(rig.Begin() == ErrorCode::None && rig.builder.Finish());
    REQUIRE(rig.builder.Cells().Size() == 1);
    const GlyphCell& box = rig.builder.Cells()[0];
    CHECK(IsBox(box, 1, 0, 8, 11) && box.advance == 10.0f);
    CHECK(rig.At(box, 1, 0) == 255 && rig.At(box, 8, 10) == 255 && rig.At(box, 2, 1) == 0 &&
          rig.At(box, 7, 9) == 0);

    // 가장 작은 글꼴에서도 가운데가 빈다.
    CellRig tiny;
    tiny.settings.height = 1;
    REQUIRE(tiny.Begin() == ErrorCode::None && tiny.builder.Finish());
    const GlyphCell& small = tiny.builder.Cells()[0];
    CHECK(small.width == 3 && small.height == 3 && small.values[4] == 0 && small.values[0] == 255);
}

// 화소를 잡기 전에 거부한다.
TEST(PrebakedGlyphCells_TooManyPixels) {
    text::FontBakeMetrics metrics = LineOfEleven;
    metrics.underlineThickness = 1.0e6f;
    CellRig rig;
    rig.settings.underline = true;
    REQUIRE(rig.Begin(metrics) == ErrorCode::None);
    CHECK(rig.Add('A', {300.0f}) == ErrorCode::CapacityExceeded);

    CellRig field;
    UseDistanceField(field.settings);
    field.settings.extendBox.left = 1024;
    field.settings.extendBox.right = 1024;
    REQUIRE(field.Begin() == ErrorCode::None);
    CHECK(field.Add('A', {80.0f, 8, 8, 0, 8}) == ErrorCode::CapacityExceeded);
}

// 큰 그림의 32 × 32 사각형은 줄이면 4 × 4다. 값은 화소 중심에서 변까지의 거리에 비례한다.
TEST(PrebakedGlyphCells_DistanceField) {
    CellRig rig;
    UseDistanceField(rig.settings);
    REQUIRE(rig.Begin() == ErrorCode::None);
    CHECK(rig.builder.Metrics().ascent == 11 && rig.builder.Metrics().descent == 3.25f);
    REQUIRE(rig.Add('A', {50.0f, 32, 32, 8, 40}) == ErrorCode::None);
    const GlyphCell* cell = rig.Find('A');
    REQUIRE(cell != nullptr);
    // 배율에 딱 맞는 변이라도 네 변에 1화소씩 넓다. 폭은 반올림하지 않는다.
    CHECK(IsBox(*cell, 0, 5, 6, 6) && cell->advance == 6.25f && cell->hasInk &&
          cell->values.Size() == 10 * 10);
    // 가운데 줄(위아래 변에서 1.5화소)을 왼쪽에서 오른쪽으로 읽는다.
    const auto expected = [](float distance) noexcept {
        const float value = 0.5f - 0.5f * distance / 4.0f;
        return static_cast<int32>(value * 255.0f + 0.5f);
    };
    const float distances[] = {2.5f, 1.5f, 0.5f, -0.5f, -1.5f, -1.5f, -0.5f, 0.5f, 1.5f, 2.5f};
    for (int32 index = 0; index < 10; ++index) {
        const int32 across = rig.At(*cell, index - 2, 7);
        const int32 down = rig.At(*cell, 2, index + 3);
        CHECK(math::Abs(across - expected(distances[index])) <= 1 &&
              math::Abs(down - expected(distances[index])) <= 1);
        // 반 화소 치우치지 않아 양쪽이 같다.
        CHECK(across == rig.At(*cell, 7 - index, 7) && across == down);
    }

    // 칸 가장자리의 값은 바깥(0.5보다 작음)이다.
    for (int32 index = 0; index < 6; ++index) {
        CHECK(rig.At(*cell, index, 5) < 128 && rig.At(*cell, 0, index + 5) < 128 &&
              rig.At(*cell, 5, index + 5) < 128 && rig.At(*cell, index, 10) < 128);
    }
}

// 배율에 맞지 않는 상자는 바깥으로 넓힌다. 문자를 더해도 앞의 칸은 같다.
TEST(PrebakedGlyphCells_DistanceFieldBoxes) {
    CellRig rig;
    UseDistanceField(rig.settings);
    REQUIRE(rig.Begin() == ErrorCode::None);
    // 가로 [-3, 2), 세로 기준선 위 1에서 아래 4까지다.
    REQUIRE(rig.Add('A', {8.0f, 5, 5, -3, 1}) == ErrorCode::None);
    const GlyphCell* alone = rig.Find('A');
    REQUIRE(alone != nullptr);
    CHECK(IsBox(*alone, -2, 9, 4, 4));
    Array<uint8> values(rig.allocator);
    REQUIRE(values.TryAppend(alone->values.View()));

    CellRig many;
    UseDistanceField(many.settings);
    REQUIRE(many.Begin() == ErrorCode::None &&
            many.Add('!', {90.0f, 80, 90, 0, 80}) == ErrorCode::None &&
            many.Add('A', {8.0f, 5, 5, -3, 1}) == ErrorCode::None);
    const GlyphCell* again = many.Find('A');
    REQUIRE(again != nullptr);
    CHECK(again->values == values);

    // 네모도 같은 길로 만든다. 높이 32의 네모는 폭 16, 높이 22, 선 2다.
    REQUIRE(rig.builder.Finish());
    const GlyphCell* box = rig.Find(MissingCharacter);
    REQUIRE(box != nullptr);
    CHECK(IsBox(*box, 1, 11 - 22 - 1, 18, 24) && box->advance == 20.0f);
    CHECK(rig.At(*box, 2, -10) > 128 && rig.At(*box, 10, 0) < 128 && rig.At(*box, 1, 0) < 128);
}

// 밑줄의 값이 여백의 끝까지 같아 이웃과 이음매가 없다. 띠의 가운데가 칸의 끝보다 띠의 위아래에서
// 더 먼 굵은 밑줄도 같다.
TEST(PrebakedGlyphCells_DistanceFieldUnderlineHasNoSeam) {
    for (const int32 thickness : {2, 6, 12}) {
        CellRig rig;
        UseDistanceField(rig.settings);
        rig.settings.underline = true;
        text::FontBakeMetrics metrics = LineOfEleven;
        metrics.underlineThickness = static_cast<float>(thickness);
        metrics.underlineCenter = 1.0f + metrics.underlineThickness * 0.5f;
        REQUIRE(rig.Begin(metrics) == ErrorCode::None);
        REQUIRE(rig.Add(' ', {44.0f}) == ErrorCode::None);
        const GlyphCell* cell = rig.Find(' ');
        REQUIRE(cell != nullptr);
        // 폭 5.5를 6으로 올리고 1씩 넓힌다. 띠는 기준선의 1화소 아래에서 시작한다.
        CHECK(IsBox(*cell, -1, 11, 8, thickness + 2) && !cell->hasInk && cell->advance == 5.5f);
        for (int32 y = 9; y < 15 + thickness; ++y) {
            // 화소 중심에서 띠의 가까운 변까지다. 안쪽이 음수다.
            const float center = static_cast<float>(y) + 0.5f;
            const float distance =
                math::Max(12.0f - center, center - static_cast<float>(12 + thickness));
            const float value = math::Clamp(0.5f - 0.5f * distance / 4.0f, 0.0f, 1.0f);
            for (int32 x = -3; x < 9; ++x) {
                CHECK(math::Abs(rig.At(*cell, x, y) - static_cast<int32>(value * 255.0f + 0.5f)) <=
                      1);
                CHECK(rig.At(*cell, x, y) == rig.At(*cell, 3, y));
            }
        }
    }
}

TEST(PrebakedGlyphCells_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished; ++attempt) {
        BakeSettings settings;
        UseDistanceField(settings);
        GlyphCellBuilder builder(failing, settings);
        text::GlyphBitmap bitmap(allocator);
        bitmap.width = 8;
        bitmap.height = 8;
        REQUIRE(bitmap.pixels.TryResize(64));
        bitmap.pixels[9] = 255;
        text::BakedGlyph glyph;
        glyph.codePoint = 'A';
        failing.FailOnAttempt(attempt);
        auto done = builder.Begin(LineOfEleven);
        if (done) {
            done = builder.Add(glyph, bitmap);
        }

        if (done) {
            done = builder.Finish();
        }

        finished = done.IsOk();
        failing.DisableFailure();
        CHECK(finished ? builder.Cells().Size() == 2 : done.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0 : 1;
    }

    CHECK(failures > 0);
}

} // namespace prebaked_glyph_cells_tests_file
