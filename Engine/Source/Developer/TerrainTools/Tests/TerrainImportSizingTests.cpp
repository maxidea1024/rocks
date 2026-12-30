// 가져온 높이에 맞는 새 지형 크기(Docs/Design/Terrain 7.9.5절).
#include <TestSupport/Test.h>

#include <Core/Memory/SystemAllocator.h>
#include <TerrainTools/Files/TerrainImportSizing.h>

using namespace rocks;
namespace terrain_import_sizing_tests_file {

struct SizingCase {
    TerrainFileSize size;
    int32 currentQuads = 63;
    int32 currentSubsections = 1;
    int32 quads = 0;
    int32 subsections = 0;
    int32 countX = 0;
    int32 countY = 0;
};

bool ChoosesSizing(const SizingCase& one) noexcept {
    TerrainSizing current;
    current.subsectionSizeQuads = one.currentQuads;
    current.numSubsections = one.currentSubsections;
    const TerrainSizing chosen = TerrainImportSizing::Choose(one.size, current);
    return static_cast<bool>(chosen.Validate()) && chosen.subsectionSizeQuads == one.quads &&
           chosen.numSubsections == one.subsections && chosen.componentCountX == one.countX &&
           chosen.componentCountY == one.countY;
}

TEST(TerrainImportSizing_FindsExactSizes) {
    // 1009 - 1 = 1008 = 63 × 16 = 126 × 8이고, subsection 1이 먼저다.
    CHECK(ChoosesSizing(
        {.size = {1009, 1009}, .quads = 63, .subsections = 1, .countX = 16, .countY = 16}));
    // UE가 권하는 크기들이다.
    CHECK(ChoosesSizing(
        {.size = {8129, 8129}, .quads = 127, .subsections = 1, .countX = 64, .countY = 64}));
    CHECK(ChoosesSizing(
        {.size = {2041, 2041}, .quads = 255, .subsections = 1, .countX = 8, .countY = 8}));
    CHECK(ChoosesSizing(
        {.size = {127, 253}, .quads = 63, .subsections = 1, .countX = 2, .countY = 4}));
    // 가로와 세로가 같은 배치에 함께 맞아야 한다: 15와 7은 7 quad에만 맞는다.
    CHECK(ChoosesSizing({.size = {8, 15}, .quads = 7, .subsections = 1, .countX = 1, .countY = 2}));
}

TEST(TerrainImportSizing_GrowsSectionToCover) {
    // 63 × 32 = 2016이라 2017까지는 지금 크기다. 2017은 꼭 맞으므로 2016을 본다.
    CHECK(ChoosesSizing(
        {.size = {2016, 100}, .quads = 63, .subsections = 1, .countX = 32, .countY = 2}));
    CHECK(ChoosesSizing(
        {.size = {2018, 100}, .quads = 127, .subsections = 1, .countX = 16, .countY = 1}));
    // 지금 subsection 수를 지키고, 지금보다 작은 subsection은 고르지 않는다.
    CHECK(ChoosesSizing({.size = {100, 100},
                         .currentQuads = 31,
                         .currentSubsections = 2,
                         .quads = 31,
                         .subsections = 2,
                         .countX = 2,
                         .countY = 2}));
    // 지금 값이 허용 범위 밖이면 가장 작은 것부터 본다.
    CHECK(ChoosesSizing({.size = {100, 100},
                         .currentQuads = 64,
                         .currentSubsections = 3,
                         .quads = 7,
                         .subsections = 1,
                         .countX = 15,
                         .countY = 15}));
    // 한 정점짜리도 component 하나는 있다. 0은 모든 크기로 나뉘어 가장 큰 것이 맞는다.
    CHECK(
        ChoosesSizing({.size = {1, 1}, .quads = 255, .subsections = 1, .countX = 1, .countY = 1}));
}

TEST(TerrainImportSizing_ClampsToTerrainLimit) {
    // 8192는 어느 배치에도 맞지 않는다. 255 × 1은 33칸이라 255 × 2로 가고, 17칸을 16으로 자른다.
    const TerrainFileSize large{.width = 8192, .height = 8192};
    CHECK(
        ChoosesSizing({.size = large, .quads = 255, .subsections = 2, .countX = 16, .countY = 16}));
    const TerrainSizing chosen = TerrainImportSizing::Choose(large, {});
    CHECK(chosen.VertexCountX() == 8161);
    CHECK(TerrainImportSizing::IsCropped(large, chosen));

    CHECK(ChoosesSizing(
        {.size = {16384, 2}, .quads = 255, .subsections = 2, .countX = 16, .countY = 1}));
    // 꼭 맞아도 상한을 넘으면 자른다: 16321 = 255 × 64 + 1.
    CHECK(ChoosesSizing(
        {.size = {16321, 256}, .quads = 255, .subsections = 1, .countX = 32, .countY = 1}));

    CHECK(!TerrainImportSizing::IsCropped({1009, 1009},
                                          TerrainImportSizing::Choose({1009, 1009}, {})));
}

TerrainSizing SmallSizing(int32 countX, int32 countY) noexcept {
    TerrainSizing sizing;
    sizing.subsectionSizeQuads = 7;
    sizing.componentCountX = countX;
    sizing.componentCountY = countY;
    return sizing;
}

// 자리를 그대로 값에 담아 어디서 왔는지 알 수 있게 한다.
void FillPositions(const TerrainFileSize& size, Array<uint16>& heights) noexcept {
    for (int32 y = 0; y < size.height; ++y) {
        for (int32 x = 0; x < size.width; ++x) {
            REQUIRE(heights.TryPushBack(static_cast<uint16>(y * 256 + x)));
        }
    }
}

TEST(TerrainImportSizing_FitCopiesSameSize) {
    SystemAllocator allocator;
    const TerrainFileSize size{.width = 15, .height = 8};
    Array<uint16> heights(allocator);
    FillPositions(size, heights);
    Array<uint16> out(allocator);
    REQUIRE(TerrainImportSizing::Fit(heights.View(), size, SmallSizing(2, 1), out));
    REQUIRE(out.Size() == heights.Size());
    for (usize index = 0; index < out.Size(); ++index) {
        CHECK(out[index] == heights[index]);
    }
}

TEST(TerrainImportSizing_FitStretchesEdges) {
    SystemAllocator allocator;
    const TerrainFileSize size{.width = 5, .height = 4};
    Array<uint16> heights(allocator);
    FillPositions(size, heights);
    Array<uint16> out(allocator);
    // 8 × 8에 놓는다: 가로 (8 - 5) / 2 = 1, 세로 (8 - 4) / 2 = 2칸 밀린다.
    REQUIRE(TerrainImportSizing::Fit(heights.View(), size, SmallSizing(1, 1), out));
    REQUIRE(out.Size() == 64);
    const int32 fromX[] = {0, 0, 1, 2, 3, 4, 4, 4};
    const int32 fromY[] = {0, 0, 0, 1, 2, 3, 3, 3};
    for (usize y = 0; y < 8; ++y) {
        for (usize x = 0; x < 8; ++x) {
            CHECK(out[y * 8 + x] == fromY[y] * 256 + fromX[x]);
        }
    }
}

TEST(TerrainImportSizing_FitCropsCenter) {
    SystemAllocator allocator;
    const TerrainFileSize size{.width = 12, .height = 9};
    Array<uint16> heights(allocator);
    FillPositions(size, heights);
    Array<uint16> out(allocator);
    // 가로 (8 - 12) / 2 = -2, 세로 (8 - 9) / 2 = 0(0 쪽으로 버린다).
    REQUIRE(TerrainImportSizing::Fit(heights.View(), size, SmallSizing(1, 1), out));
    REQUIRE(out.Size() == 64);
    for (int32 y = 0; y < 8; ++y) {
        for (int32 x = 0; x < 8; ++x) {
            CHECK(out[static_cast<usize>(y * 8 + x)] == y * 256 + x + 2);
        }
    }
}

TEST(TerrainImportSizing_FitRefusesWrongInput) {
    SystemAllocator allocator;
    const uint16 heights[] = {1, 2, 3, 4};
    Array<uint16> out(allocator);
    REQUIRE(out.TryPushBack(uint16{7}));
    CHECK(TerrainImportSizing::Fit(heights, {3, 2}, SmallSizing(1, 1), out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
    CHECK(TerrainImportSizing::Fit(heights, {2, 2}, SmallSizing(0, 1), out).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace terrain_import_sizing_tests_file
