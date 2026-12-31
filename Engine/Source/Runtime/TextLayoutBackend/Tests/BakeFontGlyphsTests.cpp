#include "TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>
#include <string.h>

using namespace rocks;
namespace bake_font_glyphs_tests_file {

// 글리프 굽기의 시험이다(Docs/Design/Font 16.5절). 실제 글꼴 파일을 쓴다. 글꼴의 값은 fontTools로
// 읽었다.

namespace {

using Problem = text::FontBakeProblem;

#define ROCKS_BAKE_ROBOTO                                                                          \
    "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
#define ROCKS_BAKE_GENERATED "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/"

constexpr const char* RegularPath = ROCKS_BAKE_ROBOTO "Roboto-Regular.ttf";
constexpr const char* BoldItalicPath = ROCKS_BAKE_ROBOTO "Roboto-BoldItalic.ttf";
constexpr const char* CollectionPath = ROCKS_BAKE_GENERATED "Roboto-NotoNaskhArabic.ttc";
constexpr const char* OpenTypePath = ROCKS_BAKE_GENERATED "Roboto-Ascii.otf";
// 높이 109의 컬러 비트맵만 있다.
constexpr const char* EmojiPath = ROCKS_BAKE_GENERATED "NotoColorEmoji-U1F600.ttf";
constexpr const char* ArabicPath =
    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic/google-fonts-06bfe0d62a98/ofl/"
    "notonaskharabic/NotoNaskhArabic-wght.ttf";

#undef ROCKS_BAKE_ROBOTO
#undef ROCKS_BAKE_GENERATED

constexpr uint32 GrinningFace = 0x1F600;
constexpr uint32 EmojiStrike = 109;
// 폭이 12 em인 글리프다.
constexpr uint32 Bismillah = 0xFDFD;
// Roboto-Regular의 'A' 글리프 번호다.
constexpr uint16 RobotoGlyphA = 38;
constexpr uint32 Unassigned = 0xE123;

// 받은 것을 모두 적어 둔다. failAt번째 글리프에서 failure를 돌려준다.
class RecordingSink final : public text::FontBakeSink {
public:
    struct Glyph {
        Glyph(const text::BakedGlyph& source, Allocator& allocator) noexcept
            : info(source), bitmap(allocator) {
        }

        text::BakedGlyph info;
        text::GlyphBitmap bitmap;
    };

    explicit RecordingSink(Allocator& allocator) noexcept
        : glyphs(allocator), allocator_(allocator) {
    }

    Result<void> Begin(const text::FontBakeMetrics& value) noexcept override {
        ++begins;
        metrics = value;
        return failure != ErrorCode::None && failAt == NumericLimits<usize>::Max()
                   ? Result<void>::Failure(failure)
                   : Result<void>::Success();
    }

    Result<void> Add(const text::BakedGlyph& glyph, text::GlyphBitmap& bitmap) noexcept override {
        if (glyphs.Size() == failAt) {
            return Result<void>::Failure(failure);
        }

        auto added = glyphs.TryEmplaceBack(glyph, allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->bitmap = Move(bitmap);
        return Result<void>::Success();
    }

    const Glyph* Find(uint32 codePoint) const noexcept {
        for (const Glyph& glyph : glyphs) {
            if (glyph.info.codePoint == codePoint) {
                return &glyph;
            }
        }

        return nullptr;
    }

    uint32 begins = 0;
    text::FontBakeMetrics metrics;
    Array<Glyph> glyphs;
    // failAt이 가장 큰 값이면 Begin에서 실패한다.
    usize failAt = NumericLimits<usize>::Max() - 1;
    ErrorCode failure = ErrorCode::None;

private:
    Allocator& allocator_;
};

struct BakeRig {
    explicit BakeRig(const char* path) noexcept : bytes(allocator), sink(allocator) {
        ready = textlayouttest::ReadTestFile(path, bytes);
    }

    ErrorCode Bake(const text::FontBakeRequest& request) noexcept {
        sink.glyphs.Clear();
        sink.begins = 0;
        auto baked = text::BakeFontGlyphs(allocator, bytes.View(), request, sink, failure);
        return baked ? ErrorCode::None : baked.Error();
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
    RecordingSink sink;
    text::FontBakeFailure failure;
    bool ready = false;
};

bool SamePixels(const text::GlyphBitmap& left, const text::GlyphBitmap& right) noexcept {
    return left.width == right.width && left.height == right.height &&
           left.bearingX == right.bearingX && left.bearingY == right.bearingY &&
           left.pixels.Size() == right.pixels.Size() &&
           memcmp(left.pixels.Data(), right.pixels.Data(), left.pixels.Size()) == 0;
}

uint64 InkSum(const text::GlyphBitmap& bitmap) noexcept {
    uint64 sum = 0;
    for (const uint8 pixel : bitmap.pixels) {
        sum += pixel;
    }

    return sum;
}

// 실행 중에 쓰는 래스터로 글자 하나를 그린다. 크기 0.75 × 화소가 96 DPI에서 그 화소 높이다.
bool DrawAtRuntime(Allocator& allocator, Span<const uint8> bytes, uint32 codePoint,
                   uint32 pixelHeight, text::GlyphBitmap& out) noexcept {
    if (!textlayouttest::EnsureTextLibraries()) {
        return false;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        return false;
    }

    auto faces = text::FontFaceCache::TryCreate(allocator, Move(backend.Value()));
    auto data = text::FontFaceData::TryCreate(allocator, bytes);
    if (!faces || !data) {
        return false;
    }

    auto id = faces.Value()->Acquire({.data = Move(data.Value())});
    if (!id) {
        return false;
    }

    bool drawn = false;
    if (auto face = faces.Value()->Open(id.Value()); face) {
        auto glyph = face.Value()->GlyphIndex(codePoint);
        drawn = glyph && face.Value()
                             ->Rasterize({.glyphIndex = glyph.Value(),
                                          .size = static_cast<float>(pixelHeight) * 0.75f},
                                         out)
                             .IsOk();
    }

    faces.Value()->Release(id.Value());
    return drawn;
}

void AppendBigEndian(Array<uint8>& bytes, uint32 value, uint32 count) noexcept {
    for (uint32 index = count; index > 0; --index) {
        REQUIRE(bytes.TryPushBack(static_cast<uint8>(value >> ((index - 1) * 8))));
    }
}

// 글꼴의 문자 맵을 encoding의 맵 하나로 바꾼다(플랫폼 3). first와 그 다음 문자가 glyph와 그 다음
// 글리프다. 새 표를 파일 끝에 붙이고 표 목록이 그것을 가리키게 한다.
void ReplaceCharacterMap(Array<uint8>& bytes, uint32 encoding, uint32 first,
                         uint16 glyph) noexcept {
    constexpr usize RecordsAt = 12;
    constexpr usize RecordBytes = 16;
    constexpr uint32 TableBytes = 4 + 8 + 14;
    REQUIRE(bytes.Size() % 4 == 0 || bytes.TryResize((bytes.Size() + 3) / 4 * 4));
    const usize table = bytes.Size();
    AppendBigEndian(bytes, 0, 2);
    AppendBigEndian(bytes, 1, 2);
    AppendBigEndian(bytes, 3, 2);
    AppendBigEndian(bytes, encoding, 2);
    AppendBigEndian(bytes, 12, 4);
    // 형식 6: 이어지는 문자의 글리프 목록이다.
    for (const uint32 value : {6u, 14u, 0u, first, 2u, uint32{glyph}, uint32{glyph} + 1}) {
        AppendBigEndian(bytes, value, 2);
    }

    REQUIRE(bytes.Size() == table + TableBytes);
    bool found = false;
    const usize records = static_cast<usize>(bytes[4]) << 8 | bytes[5];
    for (usize index = 0; index < records; ++index) {
        uint8* record = bytes.Data() + RecordsAt + index * RecordBytes;
        if (memcmp(record, "cmap", 4) == 0) {
            found = true;
            for (uint32 byte = 0; byte < 4; ++byte) {
                record[8 + byte] = static_cast<uint8>(table >> ((3 - byte) * 8));
                record[12 + byte] = static_cast<uint8>(TableBytes >> ((3 - byte) * 8));
            }
        }
    }

    REQUIRE(found);
}

} // namespace

// 구운 글자는 같은 화소 높이로 실행 중에 그린 글자와 화소까지 같다.
TEST(BakeFontGlyphs_MatchesTheRuntimeRaster) {
    BakeRig rig(RegularPath);
    REQUIRE(rig.ready);
    const uint32 codePoints[] = {' ', 'A', 'g', 'j', 0xE9, Unassigned};
    for (const uint32 height : {16u, 32u}) {
        REQUIRE(rig.Bake({.pixelHeight = height, .codePoints = codePoints}) == ErrorCode::None);
        CHECK(rig.sink.begins == 1);
        // 글꼴에 없는 문자는 오지 않는다. 끝은 .notdef다.
        REQUIRE(rig.sink.glyphs.Size() == 6);
        for (usize index = 0; index < 5; ++index) {
            const RecordingSink::Glyph& glyph = rig.sink.glyphs[index];
            CHECK(glyph.info.codePoint == codePoints[index] && glyph.info.index == index);
            CHECK(!glyph.info.isMissingGlyph && glyph.info.advance > 0.0f);
            CHECK(glyph.info.advance == math::Floor(glyph.info.advance));
            CHECK(glyph.bitmap.content == text::FontAtlasContent::Alpha);
            text::GlyphBitmap drawn(rig.allocator);
            REQUIRE(
                DrawAtRuntime(rig.allocator, rig.bytes.View(), codePoints[index], height, drawn));
            CHECK(SamePixels(glyph.bitmap, drawn));
        }

        const RecordingSink::Glyph& missing = rig.sink.glyphs[5];
        CHECK(missing.info.isMissingGlyph && missing.info.codePoint == 0x7F);
        CHECK(missing.info.index == 6 && InkSum(missing.bitmap) > 0);
        CHECK(rig.sink.glyphs[0].bitmap.pixels.IsEmpty() && rig.sink.glyphs[0].bitmap.width == 0);
    }
}

// em이 pixelHeight 화소다. 글꼴 단위와 같은 높이면 metric이 글꼴에 적힌 값 그대로다.
TEST(BakeFontGlyphs_MetricsAreInPixelsOfTheEm) {
    BakeRig rig(RegularPath);
    REQUIRE(rig.ready);
    REQUIRE(rig.Bake({.pixelHeight = 2048}) == ErrorCode::None);
    CHECK(rig.sink.metrics.ascender == 1900.0f && rig.sink.metrics.descender == 500.0f);
    CHECK(rig.sink.metrics.lineGap == 0.0f);
    CHECK(rig.sink.metrics.underlineCenter > 0.0f && rig.sink.metrics.underlineThickness > 0.0f);
    const float center = rig.sink.metrics.underlineCenter;
    const float thickness = rig.sink.metrics.underlineThickness;
    REQUIRE(rig.Bake({.pixelHeight = 256}) == ErrorCode::None);
    CHECK(rig.sink.metrics.ascender == 237.5f && rig.sink.metrics.descender == 62.5f);
    CHECK(rig.sink.metrics.underlineCenter == center / 8.0f);
    CHECK(rig.sink.metrics.underlineThickness == thickness / 8.0f);
    CHECK(rig.sink.glyphs.Size() == 1 && rig.sink.glyphs[0].info.isMissingGlyph);
}

TEST(BakeFontGlyphs_SynthesizesOnlyMissingStyles) {
    const uint32 codePoints[] = {'H'};
    const text::FontBakeRequest plain{.pixelHeight = 48, .codePoints = codePoints};
    text::FontBakeRequest styled = plain;
    BakeRig regular(RegularPath);
    BakeRig styledFont(BoldItalicPath);
    REQUIRE(regular.ready && styledFont.ready);
    REQUIRE(regular.Bake(plain) == ErrorCode::None);
    const float advance = regular.sink.glyphs[0].info.advance;
    const uint64 ink = InkSum(regular.sink.glyphs[0].bitmap);
    const int32 width = regular.sink.glyphs[0].bitmap.width;

    styled.bold = true;
    REQUIRE(regular.Bake(styled) == ErrorCode::None);
    CHECK(regular.sink.glyphs[0].info.advance > advance);
    CHECK(InkSum(regular.sink.glyphs[0].bitmap) > ink);
    styled.bold = false;
    styled.italic = true;
    REQUIRE(regular.Bake(styled) == ErrorCode::None);
    // 기울임은 폭을 넓히지만 다음 글자의 자리는 바꾸지 않는다.
    CHECK(regular.sink.glyphs[0].info.advance == advance);
    CHECK(regular.sink.glyphs[0].bitmap.width > width);

    styled.bold = true;
    BakeRig again(BoldItalicPath);
    REQUIRE(again.ready && styledFont.Bake(plain) == ErrorCode::None);
    REQUIRE(again.Bake(styled) == ErrorCode::None);
    CHECK(SamePixels(styledFont.sink.glyphs[0].bitmap, again.sink.glyphs[0].bitmap));
    CHECK(styledFont.sink.glyphs[0].info.advance == again.sink.glyphs[0].info.advance);
}

TEST(BakeFontGlyphs_AntialiasingAndHinting) {
    BakeRig rig(RegularPath);
    REQUIRE(rig.ready);
    const uint32 codePoints[] = {'O'};
    REQUIRE(rig.Bake({.pixelHeight = 20, .antialiasing = false, .codePoints = codePoints}) ==
            ErrorCode::None);
    bool hasInk = false;
    for (const uint8 pixel : rig.sink.glyphs[0].bitmap.pixels) {
        CHECK(pixel == 0 || pixel == 255);
        hasInk = hasInk || pixel != 0;
    }

    CHECK(hasInk);
    // 격자에 맞추지 않으면 폭이 글꼴 단위에 비례한다. 1.5배로 그리면 정확히 1.5배다.
    REQUIRE(rig.Bake({.pixelHeight = 1024, .hinting = false, .codePoints = codePoints}) ==
            ErrorCode::None);
    const float advance = rig.sink.glyphs[0].info.advance;
    REQUIRE(rig.Bake({.pixelHeight = 1536, .hinting = false, .codePoints = codePoints}) ==
            ErrorCode::None);
    CHECK(math::Abs(rig.sink.glyphs[0].info.advance - advance * 1.5f) < 0.05f);
}

TEST(BakeFontGlyphs_ReadsCollectionsAndPostScriptOutlines) {
    BakeRig collection(CollectionPath);
    BakeRig openType(OpenTypePath);
    REQUIRE(collection.ready && openType.ready);
    // 둘째 글꼴에만 있는 아랍 문자다.
    const uint32 codePoints[] = {0x0628};
    REQUIRE(collection.Bake({.pixelHeight = 32, .codePoints = codePoints}) == ErrorCode::None);
    CHECK(collection.sink.glyphs.Size() == 1);
    REQUIRE(collection.Bake({.subFaceIndex = 1, .pixelHeight = 32, .codePoints = codePoints}) ==
            ErrorCode::None);
    CHECK(collection.sink.glyphs.Size() == 2 && InkSum(collection.sink.glyphs[0].bitmap) > 0);
    const uint32 letters[] = {'A', 'B'};
    REQUIRE(openType.Bake({.pixelHeight = 32, .codePoints = letters}) == ErrorCode::None);
    CHECK(openType.sink.glyphs.Size() == 3 && InkSum(openType.sink.glyphs[1].bitmap) > 0);
}

// 비트맵만 있는 글꼴은 요청보다 큰 비트맵을 줄이고, 컬러는 알파만 남긴다.
TEST(BakeFontGlyphs_BitmapFontsKeepTheirAlpha) {
    BakeRig rig(EmojiPath);
    REQUIRE(rig.ready);
    const uint32 codePoints[] = {GrinningFace};
    for (const uint32 height : {EmojiStrike, 32u}) {
        REQUIRE(rig.Bake({.pixelHeight = height, .codePoints = codePoints}) == ErrorCode::None);
        const RecordingSink::Glyph* face = rig.sink.Find(GrinningFace);
        REQUIRE(face != nullptr);
        text::GlyphBitmap color(rig.allocator);
        REQUIRE(DrawAtRuntime(rig.allocator, rig.bytes.View(), GrinningFace, height, color));
        REQUIRE(color.content == text::FontAtlasContent::Color);
        CHECK(face->bitmap.content == text::FontAtlasContent::Alpha);
        CHECK(face->bitmap.width == color.width && face->bitmap.height == color.height);
        CHECK(face->bitmap.bearingX == color.bearingX && face->bitmap.bearingY == color.bearingY);
        REQUIRE(face->bitmap.pixels.Size() * 4 == color.pixels.Size());
        for (usize index = 0; index < face->bitmap.pixels.Size(); ++index) {
            CHECK(face->bitmap.pixels[index] == color.pixels[index * 4 + 3]);
        }

        // 얼굴의 가운데는 불투명하다. 밝은 노랑을 회색으로 바꿨다면 0에 가깝다.
        const usize center = static_cast<usize>(face->bitmap.height / 2) * face->bitmap.width +
                             face->bitmap.width / 2;
        CHECK(face->bitmap.pixels[center] == 255);
        CHECK(face->info.advance > static_cast<float>(height));
        CHECK(rig.sink.metrics.ascender > 0.0f &&
              rig.sink.metrics.ascender <= static_cast<float>(height) * 1.5f);
    }
}

TEST(BakeFontGlyphs_SymbolFontsUseTheirOwnMap) {
    BakeRig unicode(RegularPath);
    BakeRig symbol(RegularPath);
    REQUIRE(unicode.ready && symbol.ready);
    const uint32 codePoints[] = {'A', 'B', 0xF041};
    REQUIRE(unicode.Bake({.pixelHeight = 24, .codePoints = codePoints}) == ErrorCode::None);

    // U+F041부터 두 문자가 있는 기호 글꼴이다.
    ReplaceCharacterMap(symbol.bytes, 0, 0xF041, RobotoGlyphA);
    CHECK(symbol.Bake({.pixelHeight = 24, .codePoints = codePoints}) == ErrorCode::Unsupported);
    CHECK(symbol.failure.problem == Problem::NoUnicodeCharacterMap && symbol.sink.begins == 0);
    REQUIRE(symbol.Bake({.pixelHeight = 24, .symbolCharacters = true, .codePoints = codePoints}) ==
            ErrorCode::None);
    REQUIRE(symbol.sink.glyphs.Size() == 4);
    CHECK(symbol.sink.glyphs[0].info.codePoint == 'A');
    CHECK(SamePixels(symbol.sink.glyphs[0].bitmap, unicode.sink.glyphs[0].bitmap));
    CHECK(SamePixels(symbol.sink.glyphs[1].bitmap, unicode.sink.glyphs[1].bitmap));
    CHECK(symbol.sink.glyphs[2].info.codePoint == 0xF041);

    // 문자를 U+F000 아래에 둔 기호 글꼴도 있다.
    BakeRig low(RegularPath);
    REQUIRE(low.ready);
    ReplaceCharacterMap(low.bytes, 0, 'A', RobotoGlyphA);
    REQUIRE(low.Bake({.pixelHeight = 24, .symbolCharacters = true, .codePoints = codePoints}) ==
            ErrorCode::None);
    CHECK(low.sink.glyphs.Size() == 3 &&
          SamePixels(low.sink.glyphs[1].bitmap, unicode.sink.glyphs[1].bitmap));
}

// 실패마다 까닭과 오류 코드가 다르다.
TEST(BakeFontGlyphs_ReportsWhyItFailed) {
    struct Row {
        const char* path;
        text::FontBakeRequest request;
        ErrorCode error;
        Problem problem;
        uint32 codePoint;
    };
    const uint32 letter[] = {'A'};
    const uint32 wide[] = {'A', Bismillah};
    const Row rows[] = {
        {RegularPath, {.pixelHeight = 0}, ErrorCode::InvalidArgument, Problem::None, 0},
        {RegularPath,
         {.pixelHeight = text::MaxBakedPixelHeight + 1},
         ErrorCode::InvalidArgument,
         Problem::None,
         0},
        {RegularPath,
         {.subFaceIndex = 1},
         ErrorCode::InvalidArgument,
         Problem::SubFaceOutOfRange,
         0},
        {CollectionPath,
         {.subFaceIndex = 2},
         ErrorCode::InvalidArgument,
         Problem::SubFaceOutOfRange,
         0},
        {CollectionPath,
         {.subFaceIndex = -1},
         ErrorCode::InvalidArgument,
         Problem::SubFaceOutOfRange,
         0},
        // 위 16 bit는 가변 글꼴의 인스턴스 번호로 읽힐 수 있다.
        {ArabicPath,
         {.subFaceIndex = 1 << 16},
         ErrorCode::InvalidArgument,
         Problem::SubFaceOutOfRange,
         0},
        {RegularPath,
         {.symbolCharacters = true, .codePoints = letter},
         ErrorCode::Unsupported,
         Problem::NoSymbolCharacterMap,
         0},
        {EmojiPath,
         {.pixelHeight = 32, .italic = true},
         ErrorCode::Unsupported,
         Problem::NeedsOutlines,
         0},
        {EmojiPath,
         {.pixelHeight = EmojiStrike + 1},
         ErrorCode::Unsupported,
         Problem::StrikesTooSmall,
         0},
        {ArabicPath,
         {.pixelHeight = text::MaxBakedPixelHeight, .hinting = false, .codePoints = wide},
         ErrorCode::CapacityExceeded,
         Problem::GlyphTooLarge,
         Bismillah},
    };
    for (const Row& row : rows) {
        BakeRig rig(row.path);
        REQUIRE(rig.ready);
        CHECK(rig.Bake(row.request) == row.error);
        CHECK(rig.failure.problem == row.problem && rig.failure.codePoint == row.codePoint);
    }

    // 겹친 윤곽도 작으면 그린다.
    BakeRig arabic(ArabicPath);
    REQUIRE(arabic.ready);
    CHECK(arabic.Bake({.pixelHeight = 64, .codePoints = wide}) == ErrorCode::None);

    BakeRig broken(RegularPath);
    REQUIRE(broken.ready);
    memset(broken.bytes.Data(), 0x5A, 64);
    CHECK(broken.Bake({.codePoints = letter}) == ErrorCode::CorruptData);
    CHECK(broken.failure.problem == Problem::UnreadableFont);
    REQUIRE(broken.bytes.TryResize(0));
    CHECK(broken.Bake({.codePoints = letter}) == ErrorCode::CorruptData);
    CHECK(broken.failure.problem == Problem::UnreadableFont);
}

// sink의 오류는 그대로 돌아오고 까닭은 비어 있다.
TEST(BakeFontGlyphs_StopsWhenTheSinkFails) {
    BakeRig rig(RegularPath);
    REQUIRE(rig.ready);
    const uint32 codePoints[] = {'A', 'B', 'C'};
    rig.sink.failure = ErrorCode::Cancelled;
    rig.sink.failAt = 1;
    CHECK(rig.Bake({.codePoints = codePoints}) == ErrorCode::Cancelled);
    CHECK(rig.sink.glyphs.Size() == 1 && rig.failure.problem == Problem::None);
    rig.sink.failAt = NumericLimits<usize>::Max();
    CHECK(rig.Bake({.codePoints = codePoints}) == ErrorCode::Cancelled);
    CHECK(rig.sink.glyphs.IsEmpty() && rig.failure.problem == Problem::None);
}

// 몇 번째 할당이 실패하든 OutOfMemory다. FreeType이 삼킨 실패도 놓치지 않는다.
TEST(BakeFontGlyphs_ReportsOutOfMemoryAtEveryAllocation) {
    for (const char* path : {OpenTypePath, EmojiPath}) {
        BakeRig rig(path);
        REQUIRE(rig.ready);
        const uint32 codePoints[] = {'A', GrinningFace};
        const text::FontBakeRequest request{.pixelHeight = 32, .codePoints = codePoints};
        constexpr uint32 MostAttempts = 5000;
        for (const bool persistent : {false, true}) {
            bool finished = false;
            for (uint32 attempt = 1; attempt < MostAttempts && !finished; ++attempt) {
                test::NFailAllocator failing(rig.allocator);
                RecordingSink sink(rig.allocator);
                persistent ? failing.FailFromAttempt(attempt) : failing.FailOnAttempt(attempt);
                auto baked =
                    text::BakeFontGlyphs(failing, rig.bytes.View(), request, sink, rig.failure);
                failing.DisableFailure();
                finished = baked.IsOk();
                CHECK(finished || baked.Error() == ErrorCode::OutOfMemory);
            }

            CHECK(finished);
        }
    }
}

} // namespace bake_font_glyphs_tests_file
