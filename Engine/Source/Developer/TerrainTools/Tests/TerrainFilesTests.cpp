// 지형 높이 파일의 형식과 타일(Docs/Design/Terrain 7.9.5절).
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

#include "TerrainFileTestFolder.h"

#include <Core/Move.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainFileTiles.h>
#include <TerrainTools/Files/TerrainSampleFile.h>

using namespace rocks;
namespace terrain_files_tests_file {

using terrain_file_test::FileTestFolder;

struct OpenedHeights {
    explicit OpenedHeights(Allocator& allocator) noexcept : heights(allocator) {
    }

    TerrainFileReport report;
    TerrainFileSize size;
    bool isTiled = false;
    Array<uint16> heights;
};

// 형식 등록부로 name을 열고 첫 크기로 읽는다.
void OpenHeights(FileTestFolder& folder, StringView name, bool flipY, OpenedHeights& out) noexcept {
    TerrainFileFormatRegistry formats;
    REQUIRE(formats.AddDefaults());
    TerrainHeightFile file;
    const StringView path = folder.Path(name);
    out.report = file.Open(FileTestFolder::Files(), path, formats.FindHeight(path), flipY);
    if (out.report.IsError()) {
        CHECK(file.Sizes().IsEmpty());
        return;
    }

    REQUIRE(file.Sizes().Size() == 1);
    out.size = file.Sizes()[0];
    out.isTiled = file.IsTiled();
    out.report.Merge(file.Read(FileTestFolder::Files(), 0, out.heights));
    if (out.report.IsError()) {
        CHECK(out.heights.IsEmpty());
    }
}

bool HoldsHeights(const OpenedHeights& opened, int32 width, int32 height,
                  Span<const uint16> expected) noexcept {
    if (opened.size.width != width || opened.size.height != height ||
        opened.heights.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (opened.heights[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

TEST(TerrainFiles_ReadsSixteenBitPng) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    // 위아래 byte가 다른 값이라 순서가 바뀌면 걸린다.
    const uint16 heights[] = {0, 1, 0x1234, 0x8000, 0xFF00, 0xFFFF};
    REQUIRE(folder.WritePng("Peak.png", raster::PixelFormat::G16, 3, 2, heights));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Peak.png", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Success);
    CHECK(!opened.isTiled);
    CHECK(HoldsHeights(opened, 3, 2, heights));
}

TEST(TerrainFiles_WidensEightBitPng) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 values[] = {0, 1, 128, 255};
    REQUIRE(folder.WritePng("Low.PNG", raster::PixelFormat::G8, 2, 2, values));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Low.PNG", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Warning);
    CHECK(!opened.report.message.IsEmpty());
    const uint16 expected[] = {0, 257, 128 * 257, 65535};
    CHECK(HoldsHeights(opened, 2, 2, expected));
}

TEST(TerrainFiles_TakesRedOfColorPng) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 wide[] = {0x1234, 7, 8, 0xFFFF, 0x4321, 9, 10, 0xFFFF};
    REQUIRE(folder.WritePng("Wide.png", raster::PixelFormat::RGBA16, 2, 1, wide));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Wide.png", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Warning);
    const uint16 expectedWide[] = {0x1234, 0x4321};
    CHECK(HoldsHeights(opened, 2, 1, expectedWide));

    const uint16 narrow[] = {200, 7, 8, 255, 3, 9, 10, 255};
    REQUIRE(folder.WritePng("Narrow.png", raster::PixelFormat::RGBA8, 1, 2, narrow));
    OpenedHeights second(folder.allocator);
    OpenHeights(folder, "Narrow.png", false, second);
    CHECK(second.report.outcome == TerrainFileOutcome::Warning);
    const uint16 expectedNarrow[] = {200 * 257, 3 * 257};
    CHECK(HoldsHeights(second, 1, 2, expectedNarrow));
}

TEST(TerrainFiles_RefusesDamagedPng) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    REQUIRE(folder.WriteText("Text.png", "This is not a picture, and it is long enough."));
    OpenedHeights text(folder.allocator);
    OpenHeights(folder, "Text.png", false, text);
    CHECK(text.report.error == ErrorCode::CorruptData);

    REQUIRE(folder.WriteText("Short.png", "short"));
    OpenedHeights shortFile(folder.allocator);
    OpenHeights(folder, "Short.png", false, shortFile);
    CHECK(shortFile.report.error == ErrorCode::CorruptData);

    // 헤더는 온전하고 픽셀이 없는 파일이다. 크기는 보이고 읽기가 실패한다.
    const uint8 cut[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I',
                         'H',  'D', 'R', 0,   0,    0,    4,    0,    0, 0, 4, 16, 0};
    REQUIRE(folder.Write("Cut.png", cut));
    OpenedHeights truncated(folder.allocator);
    OpenHeights(folder, "Cut.png", false, truncated);
    CHECK(truncated.size == (TerrainFileSize{.width = 4, .height = 4}));
    CHECK(truncated.report.error == ErrorCode::CorruptData);

    // 한 변이 상한을 넘는 헤더는 풀기 전에 거부한다.
    uint8 large[sizeof(cut)] = {};
    platform::MemoryCopy(large, cut, sizeof(cut));
    large[18] = 0x40;
    large[19] = 0x01;
    REQUIRE(folder.Write("Large.png", large));
    OpenedHeights tooLarge(folder.allocator);
    OpenHeights(folder, "Large.png", false, tooLarge);
    CHECK(tooLarge.report.error == ErrorCode::CapacityExceeded);

    OpenedHeights missing(folder.allocator);
    OpenHeights(folder, "Missing.png", false, missing);
    CHECK(missing.report.error == ErrorCode::NotFound);
}

TEST(TerrainFiles_ReadsSquareR16) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 heights[] = {0, 1, 0x1234, 0x8000, 0xFF00, 0xFFFF, 5, 6, 7};
    REQUIRE(folder.WriteRaw("Square.r16", heights));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Square.r16", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Success);
    CHECK(HoldsHeights(opened, 3, 3, heights));
}

TEST(TerrainFiles_ReadsRawSizeFile) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 heights[] = {10, 20, 30, 40, 50, 60};
    REQUIRE(folder.WriteRaw("Wide.raw", heights));
    // 실수로 적은 정수도 받는다.
    REQUIRE(folder.WriteText("Wide.json", "{\"width\": 3.0, \"height\": 2, \"bpp\": 16}"));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Wide.raw", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Success);
    CHECK(HoldsHeights(opened, 3, 2, heights));

    REQUIRE(folder.WriteRaw("Tall.r16", heights));
    REQUIRE(folder.WriteText("Tall.json", "{\"width\": 1, \"height\": 6, \"bpp\": 16}"));
    OpenedHeights tall(folder.allocator);
    OpenHeights(folder, "Tall.r16", false, tall);
    CHECK(HoldsHeights(tall, 1, 6, heights));
}

TEST(TerrainFiles_RefusesUnknownRawSize) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 square[] = {1, 2, 3, 4};
    const uint16 other[] = {1, 2, 3, 4, 5, 6};

    // .raw는 정사각형이어도 크기 파일이 있어야 한다.
    REQUIRE(folder.WriteRaw("NoSize.raw", square));
    OpenedHeights noSize(folder.allocator);
    OpenHeights(folder, "NoSize.raw", false, noSize);
    CHECK(noSize.report.error == ErrorCode::NotFound);

    REQUIRE(folder.WriteRaw("NotSquare.r16", other));
    OpenedHeights notSquare(folder.allocator);
    OpenHeights(folder, "NotSquare.r16", false, notSquare);
    CHECK(notSquare.report.error == ErrorCode::InvalidArgument);

    REQUIRE(folder.WriteText("Odd.r16", "123"));
    OpenedHeights odd(folder.allocator);
    OpenHeights(folder, "Odd.r16", false, odd);
    CHECK(odd.report.error == ErrorCode::InvalidArgument);

    REQUIRE(folder.WriteText("Empty.r16", ""));
    OpenedHeights empty(folder.allocator);
    OpenHeights(folder, "Empty.r16", false, empty);
    CHECK(empty.report.error == ErrorCode::InvalidArgument);
}

TEST(TerrainFiles_RefusesWrongRawSizeFile) {
    struct Case {
        StringView json;
        ErrorCode error;
    };

    const Case cases[] = {
        {"{\"width\": 2, \"height\": 2, \"bpp\": 8}", ErrorCode::Unsupported},
        {"{\"width\": 3, \"height\": 2, \"bpp\": 16}", ErrorCode::CorruptData},
        {"{\"width\": 2, \"height\": 2}", ErrorCode::InvalidArgument},
        {"{\"width\": 2.5, \"height\": 2, \"bpp\": 16}", ErrorCode::InvalidArgument},
        {"{\"width\": \"2\", \"height\": 2, \"bpp\": 16}", ErrorCode::InvalidArgument},
        {"{\"width\": 0, \"height\": 2, \"bpp\": 16}", ErrorCode::InvalidArgument},
        {"{\"width\": 1e300, \"height\": 2, \"bpp\": 16}", ErrorCode::InvalidArgument},
        {"{\"width\": 16385, \"height\": 1, \"bpp\": 16}", ErrorCode::CapacityExceeded},
        {"[2, 2, 16]", ErrorCode::InvalidArgument},
        {"{\"width\": 2,", ErrorCode::CorruptData},
    };

    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 heights[] = {1, 2, 3, 4};
    REQUIRE(folder.WriteRaw("Case.r16", heights));
    for (const Case& one : cases) {
        REQUIRE(folder.WriteText("Case.json", one.json));
        OpenedHeights opened(folder.allocator);
        OpenHeights(folder, "Case.r16", false, opened);
        CHECK(opened.report.error == one.error);
        CHECK(!opened.report.message.IsEmpty());
    }
}

// 자리마다 값이 다른 1 × 1 타일을 쓴다.
bool WriteTile(FileTestFolder& folder, StringView name, uint16 height) noexcept {
    return folder.WriteRaw(name, Span<const uint16>(&height, 1));
}

TEST(TerrainFiles_JoinsTilesFromZero) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    // 타일은 2 × 1이다. 세로와 가로를 바꾸거나 줄 간격을 틀리면 값이 어긋난다.
    const uint16 tiles[][2] = {{1, 2}, {3, 4}, {5, 6}, {7, 8}, {9, 10}, {11, 12}};
    const StringView names[] = {"Alps_x0_y0.r16", "Alps_x1_y0.r16", "Alps_x2_y0.r16",
                                "Alps_x0_y1.r16", "Alps_x1_y1.r16", "Alps_x2_y1.r16"};
    const StringView sizes[] = {"Alps_x0_y0.json", "Alps_x1_y0.json", "Alps_x2_y0.json",
                                "Alps_x0_y1.json", "Alps_x1_y1.json", "Alps_x2_y1.json"};
    for (usize index = 0; index < 6; ++index) {
        REQUIRE(folder.WriteRaw(names[index], tiles[index]));
        REQUIRE(folder.WriteText(sizes[index], "{\"width\": 2, \"height\": 1, \"bpp\": 16}"));
    }

    // 음수 자리와 이름이 다른 파일은 보지 않는다.
    REQUIRE(WriteTile(folder, "Alps_x-1_y0.r16", 99));
    REQUIRE(WriteTile(folder, "Alps_x0_y0_old.r16", 99));
    REQUIRE(WriteTile(folder, "TheAlps_x7_y7.r16", 99));

    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Alps_x<x>_y<y>.r16", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Success);
    CHECK(opened.isTiled);
    const uint16 expected[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    CHECK(HoldsHeights(opened, 6, 2, expected));

    OpenedHeights flipped(folder.allocator);
    OpenHeights(folder, "Alps_x<x>_y<y>.r16", true, flipped);
    const uint16 expectedFlipped[] = {7, 8, 9, 10, 11, 12, 1, 2, 3, 4, 5, 6};
    CHECK(HoldsHeights(flipped, 6, 2, expectedFlipped));
}

TEST(TerrainFiles_JoinsTilesFromOne) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    // 행이 먼저 오는 이름이다. 두 자리 수는 글자 순서가 아니라 수로 놓인다.
    REQUIRE(WriteTile(folder, "v1-u1.r16", 1));
    REQUIRE(WriteTile(folder, "v1-u02.r16", 2));
    REQUIRE(WriteTile(folder, "v2-u1.r16", 3));
    REQUIRE(WriteTile(folder, "v2-u2.r16", 4));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "v<v>-u<u>.r16", false, opened);
    const uint16 expected[] = {1, 2, 3, 4};
    CHECK(HoldsHeights(opened, 2, 2, expected));

    // 1부터 세는 이름의 0은 음수 자리다.
    REQUIRE(WriteTile(folder, "v0-u0.r16", 9));
    OpenedHeights again(folder.allocator);
    OpenHeights(folder, "v<v>-u<u>.r16", false, again);
    CHECK(HoldsHeights(again, 2, 2, expected));
}

TEST(TerrainFiles_RefusesBrokenTiles) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    REQUIRE(WriteTile(folder, "A_x0_y0.r16", 1));
    REQUIRE(WriteTile(folder, "A_x1_y1.r16", 2));
    REQUIRE(WriteTile(folder, "A_x0_y1.r16", 3));
    OpenedHeights missing(folder.allocator);
    OpenHeights(folder, "A_x<x>_y<y>.r16", false, missing);
    CHECK(missing.report.error == ErrorCode::NotFound);

    // 마지막 자리가 빈 경우다.
    REQUIRE(WriteTile(folder, "B_x0_y0.r16", 1));
    REQUIRE(WriteTile(folder, "B_x1_y0.r16", 2));
    REQUIRE(WriteTile(folder, "B_x0_y1.r16", 3));
    OpenedHeights missingLast(folder.allocator);
    OpenHeights(folder, "B_x<x>_y<y>.r16", false, missingLast);
    CHECK(missingLast.report.error == ErrorCode::NotFound);

    REQUIRE(WriteTile(folder, "C_x0_y0.r16", 1));
    REQUIRE(WriteTile(folder, "C_x00_y0.r16", 2));
    OpenedHeights duplicate(folder.allocator);
    OpenHeights(folder, "C_x<x>_y<y>.r16", false, duplicate);
    CHECK(duplicate.report.error == ErrorCode::AlreadyExists);

    REQUIRE(WriteTile(folder, "D_x999999999_y0.r16", 1));
    OpenedHeights far(folder.allocator);
    OpenHeights(folder, "D_x<x>_y<y>.r16", false, far);
    CHECK(far.report.error == ErrorCode::CapacityExceeded);

    OpenedHeights oneAxis(folder.allocator);
    OpenHeights(folder, "A_x<x>_y0.r16", false, oneAxis);
    CHECK(oneAxis.report.error == ErrorCode::InvalidArgument);

    OpenedHeights none(folder.allocator);
    OpenHeights(folder, "E_x<x>_y<y>.r16", false, none);
    CHECK(none.report.error == ErrorCode::NotFound);
}

// 지금 쓴 격자 밖에 남은 타일이다. 행 우선으로 첫 파일을 준다.
TEST(TerrainFiles_FindsTilesOutside) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    for (const StringView name : {"A_x0_y0.r16", "A_x1_y0.r16", "A_x10_y0.r16", "A_x2_y0.r16",
                                  "A_x0_y1.r16", "A_x-1_y0.r16", "A_x9_y9.json", "B_x9_y9.r16"}) {
        REQUIRE(WriteTile(folder, name, 1));
    }

    String pattern(folder.allocator);
    REQUIRE(pattern.TryAssign(folder.Path("A_x<x>_y<y>.r16")));
    const auto finds = [&](IntVec2 count, StringView name) noexcept {
        String found(folder.allocator);
        CHECK(TerrainFileTiles::FindOutside(FileTestFolder::Files(), pattern.View(), count, found));
        return name.IsEmpty() ? found.IsEmpty() : found.View().EndsWith(name);
    };
    CHECK(finds(IntVec2(11, 2), {}));
    CHECK(finds(IntVec2(2, 2), "A_x2_y0.r16"));
    CHECK(finds(IntVec2(3, 2), "A_x10_y0.r16"));
    CHECK(finds(IntVec2(11, 1), "A_x0_y1.r16"));

    // 폴더가 없으면 남은 것도 없다.
    String found(folder.allocator);
    CHECK(TerrainFileTiles::FindOutside(FileTestFolder::Files(),
                                        folder.Path("None/A_x<x>_y<y>.r16"), IntVec2(1, 1), found));
    CHECK(found.IsEmpty());
    for (const StringView name : {"A.r16", "A_x<x>.r16"}) {
        const auto refused = TerrainFileTiles::FindOutside(FileTestFolder::Files(),
                                                           folder.Path(name), IntVec2(1, 1), found);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    }
}

// 세로줄마다 너비가, 가로줄마다 높이가 다를 수 있다(region마다의 파일 — 9.8.6절).
TEST(TerrainFiles_JoinsTilesOfOtherSize) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    // 너비는 2, 3이고 높이는 1, 2다.
    const uint16 first[] = {1, 2};
    const uint16 second[] = {3, 4, 5};
    const uint16 third[] = {6, 7, 11, 12};
    const uint16 fourth[] = {8, 9, 10, 13, 14, 15};
    constexpr raster::PixelFormat Format = raster::PixelFormat::G16;
    REQUIRE(folder.WritePng("T_x0_y0.png", Format, 2, 1, first));
    REQUIRE(folder.WritePng("T_x1_y0.png", Format, 3, 1, second));
    REQUIRE(folder.WritePng("T_x0_y1.png", Format, 2, 2, third));
    REQUIRE(folder.WritePng("T_x1_y1.png", Format, 3, 2, fourth));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "T_x<x>_y<y>.png", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Success && opened.isTiled);
    const uint16 expected[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    CHECK(HoldsHeights(opened, 5, 3, expected));

    OpenedHeights flipped(folder.allocator);
    OpenHeights(folder, "T_x<x>_y<y>.png", true, flipped);
    const uint16 expectedFlipped[] = {6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 1, 2, 3, 4, 5};
    CHECK(HoldsHeights(flipped, 5, 3, expectedFlipped));
}

TEST(TerrainFiles_RefusesTilesOfOtherSize) {
    const uint16 values[] = {1, 2, 3, 4};
    constexpr raster::PixelFormat Format = raster::PixelFormat::G16;
    const auto refuses = [&](uint32 width, uint32 height) noexcept {
        FileTestFolder folder;
        CHECK(folder.created);
        CHECK(folder.WritePng("T_x0_y0.png", Format, 2, 2, values));
        CHECK(folder.WritePng("T_x1_y0.png", Format, 1, 2, {values, 2}));
        CHECK(folder.WritePng("T_x0_y1.png", Format, 2, 1, {values, 2}));
        CHECK(folder.WritePng("T_x1_y1.png", Format, width, height,
                              {values, static_cast<usize>(width) * height}));
        OpenedHeights opened(folder.allocator);
        OpenHeights(folder, "T_x<x>_y<y>.png", false, opened);
        return opened.report.error == ErrorCode::InvalidArgument;
    };
    CHECK(!refuses(1, 1));
    // 위 타일과 너비가, 왼쪽 타일과 높이가 다르다. UE는 둘 다 다를 때만 거부한다.
    CHECK(refuses(2, 1));
    CHECK(refuses(1, 2));
    CHECK(refuses(2, 2));
}

TEST(TerrainFiles_KeepsWarningOfTiles) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 values[] = {1, 2};
    REQUIRE(folder.WritePng("T_x0_y0.png", raster::PixelFormat::G16, 1, 2, values));
    REQUIRE(folder.WritePng("T_x1_y0.png", raster::PixelFormat::G8, 1, 2, values));
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "T_x<x>_y<y>.png", false, opened);
    CHECK(opened.report.outcome == TerrainFileOutcome::Warning);
    const uint16 expected[] = {1, 257, 2, 514};
    CHECK(HoldsHeights(opened, 2, 2, expected));
}

TEST(TerrainFiles_MakesPatternOfTile) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    REQUIRE(WriteTile(folder, "Max2_x0_y3.r16", 1));
    REQUIRE(WriteTile(folder, "Max2_x1_y3.r16", 1));
    REQUIRE(WriteTile(folder, "V1_U1.r16", 1));
    REQUIRE(WriteTile(folder, "V2_U1.r16", 1));
    REQUIRE(WriteTile(folder, "Alone_x0_y0.r16", 1));
    REQUIRE(WriteTile(folder, "Plain.r16", 1));

    struct Case {
        StringView name;
        StringView pattern;
    };

    // 1부터 센 격자와, 빠진 줄이 있는 격자다.
    REQUIRE(WriteTile(folder, "One_x1_y1.r16", 1));
    REQUIRE(WriteTile(folder, "One_x2_y1.r16", 1));
    REQUIRE(WriteTile(folder, "Zero_x0_y0.r16", 1));
    REQUIRE(WriteTile(folder, "Zero_x0_y1.r16", 1));

    const Case cases[] = {{"Max2_x0_y3.r16", "Max2_x<x>_y<v>.r16"},
                          {"One_x2_y1.r16", "One_x<u>_y<v>.r16"},
                          {"Zero_x0_y1.r16", "Zero_x<x>_y<y>.r16"},
                          {"V1_U1.r16", "V<v>_U<u>.r16"},
                          {"Alone_x0_y0.r16", ""},
                          {"Plain.r16", ""}};
    for (const Case& one : cases) {
        String pattern(folder.allocator);
        REQUIRE(
            TerrainFileTiles::MakePattern(FileTestFolder::Files(), folder.Path(one.name), pattern));
        if (one.pattern.IsEmpty()) {
            CHECK(pattern.View().IsEmpty());
            continue;
        }

        CHECK(pattern.View() == folder.Path(one.pattern));
        CHECK(TerrainFileTiles::IsPattern(pattern.View()));
    }

    // 만든 경로로 바로 열린다.
    Array<TerrainFileTile> tiles(folder.allocator);
    IntVec2 count;
    CHECK(!TerrainFileTiles::Find(FileTestFolder::Files(), folder.Path("One_x<u>_y<v>.r16"), false,
                                  tiles, count)
               .IsError());
    CHECK(count == IntVec2(2, 1));

    CHECK(!TerrainFileTiles::IsPattern("Maps<x>/Plain.png"));
}

class CountingHeightFormat final : public TerrainHeightFileFormat {
public:
    explicit CountingHeightFormat(Span<const StringView> extensions) noexcept
        : extensions_(extensions) {
    }

    Text Description() const noexcept override {
        return Text::FromValue("Test");
    }

    Span<const StringView> Extensions() const noexcept override {
        return extensions_;
    }

    TerrainFileReport ReadSizes(platform::FileSystem&, StringView,
                                Array<TerrainFileSize>&) const noexcept override {
        return {};
    }

    TerrainFileReport Read(platform::FileSystem&, StringView, const TerrainFileSize&,
                           Array<uint16>&) const noexcept override {
        return {};
    }

private:
    Span<const StringView> extensions_;
};

TEST(TerrainFiles_RegistryHoldsFormats) {
    SystemAllocator allocator;
    TerrainFileFormatRegistry formats;
    REQUIRE(formats.AddDefaults());
    CHECK(formats.HeightFormats().Size() == 2);
    CHECK(formats.AddDefaults().Error() == ErrorCode::AlreadyExists);
    CHECK(formats.HeightFormats().Size() == 2);
    CHECK(formats.FindHeight("Maps/A.PNG"));
    CHECK(formats.FindHeight("A.r16").format == formats.FindHeight("A.raw").format);
    CHECK(!formats.FindHeight("A.tif"));
    CHECK(!formats.FindHeight("png"));
    CHECK(!formats.FindHeight(""));

    static constexpr StringView Taken[] = {"tif", "PNG"};
    static constexpr StringView Free[] = {"tif"};
    auto taken = SharedPtr<CountingHeightFormat>::TryMake(allocator, Span<const StringView>(Taken));
    REQUIRE(taken);
    CHECK(formats.AddHeight(Move(taken).Value()).Error() == ErrorCode::AlreadyExists);
    CHECK(formats.AddHeight({}).Error() == ErrorCode::InvalidArgument);
    auto none = SharedPtr<CountingHeightFormat>::TryMake(allocator, Span<const StringView>());
    REQUIRE(none);
    CHECK(formats.AddHeight(Move(none).Value()).Error() == ErrorCode::InvalidArgument);

    auto made = SharedPtr<CountingHeightFormat>::TryMake(allocator, Span<const StringView>(Free));
    REQUIRE(made);
    const SharedPtr<const TerrainHeightFileFormat> own = Move(made.Value());
    REQUIRE(formats.AddHeight(own));
    CHECK(formats.FindHeight("A.tif").format == own);
    formats.RemoveHeight(*own);
    formats.RemoveHeight(*own);
    CHECK(!formats.FindHeight("A.tif"));

    // 등록부와 찾은 쪽이 모두 놓아야 모듈이 내려갈 수 있다. 놓는 순서는 형식이 먼저다.
    struct Module {
        const SharedPtr<const TerrainHeightFileFormat>& format;
        int32 leases = 0;
        // 마지막 lease를 놓을 때 형식을 쥔 수다.
        usize formatUses = 0;
    };

    Module module{.format = own};
    auto lease = ModuleLease::Acquire(
        &module, [](void* context) noexcept { ++static_cast<Module*>(context)->leases; },
        [](void* context) noexcept {
            Module& released = *static_cast<Module*>(context);
            --released.leases;
            released.formatUses = released.format.UseCount();
        });
    REQUIRE(lease);
    REQUIRE(formats.AddHeight(own, Move(lease.Value())));
    CHECK(module.leases == 1);
    TerrainHeightFormatRef found = formats.FindHeight("A.tif");
    CHECK(module.leases == 2);
    formats.RemoveHeight(*own);
    CHECK(module.leases == 1);
    found = {};
    CHECK(module.leases == 0 && module.formatUses == 1);
    CHECK(formats.HeightFormats().Size() == 2);
}

TEST(TerrainFiles_NoticesChangedTiles) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    const uint16 heights[] = {1, 2, 3, 4};
    REQUIRE(folder.WriteRaw("T_x0_y0.r16", heights) && folder.WriteRaw("T_x1_y0.r16", heights));
    TerrainFileFormatRegistry formats;
    REQUIRE(formats.AddDefaults());
    const StringView pattern = folder.Path("T_x<x>_y<y>.r16");
    TerrainHeightFile file;
    REQUIRE(
        !file.Open(FileTestFolder::Files(), pattern, formats.FindHeight(pattern), false).IsError());
    CHECK(!file.HasChanged(FileTestFolder::Files()));

    const uint16 larger[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    REQUIRE(folder.WriteRaw("T_x1_y0.r16", larger));
    CHECK(file.HasChanged(FileTestFolder::Files()));

    // 다시 열면 지금 모습을 기준으로 삼는다.
    REQUIRE(folder.WriteRaw("T_x0_y0.r16", larger));
    REQUIRE(!file.Open(FileTestFolder::Files(), folder.Path("T_x<x>_y<y>.r16"),
                       formats.FindHeight("T.r16"), false)
                 .IsError());
    CHECK(!file.HasChanged(FileTestFolder::Files()));
    const StringView removed = folder.Path("T_x0_y0.r16");
    REQUIRE(FileTestFolder::Files().Delete(removed.Data(), removed.ByteCount()));
    CHECK(file.HasChanged(FileTestFolder::Files()));
}

TEST(TerrainFiles_NoticesChangedSizeFile) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    TerrainFileFormatRegistry formats;
    REQUIRE(formats.AddDefaults());
    const uint16 heights[] = {1, 2, 3, 4};
    REQUIRE(folder.WriteRaw("Peak.r16", heights));
    TerrainHeightFile file;
    CHECK(file.HasChanged(FileTestFolder::Files()));
    const auto open = [&](StringView name) noexcept {
        return file.Open(FileTestFolder::Files(), folder.Path(name), formats.FindHeight(name),
                         false);
    };

    // 없던 크기 파일이 생기고, 내용이 바뀌고, 사라지는 것을 모두 본다.
    REQUIRE(!open("Peak.r16").IsError());
    CHECK(!file.HasChanged(FileTestFolder::Files()));
    REQUIRE(folder.WriteText("Peak.json", "{\"width\": 4, \"height\": 1, \"bpp\": 16}"));
    CHECK(file.HasChanged(FileTestFolder::Files()));
    REQUIRE(!open("Peak.r16").IsError());
    file.ReleaseFormat();
    CHECK(!file.HasChanged(FileTestFolder::Files()));
    REQUIRE(folder.WriteText("Peak.json", "{\"width\":  1, \"height\": 4, \"bpp\": 16}"));
    CHECK(file.HasChanged(FileTestFolder::Files()));
    REQUIRE(!open("Peak.r16").IsError());
    const StringView removed = folder.Path("Peak.json");
    REQUIRE(FileTestFolder::Files().Delete(removed.Data(), removed.ByteCount()));
    CHECK(file.HasChanged(FileTestFolder::Files()));

    // 열지 못한 파일은 다시 열어 봐야 안다.
    CHECK(open("Missing.r16").IsError());
    CHECK(file.HasChanged(FileTestFolder::Files()));
}

TEST(TerrainFiles_RefusesUnknownFormat) {
    FileTestFolder folder;
    REQUIRE(folder.created);
    OpenedHeights opened(folder.allocator);
    OpenHeights(folder, "Peak.tif", false, opened);
    CHECK(opened.report.error == ErrorCode::Unsupported);
}

} // namespace terrain_files_tests_file
