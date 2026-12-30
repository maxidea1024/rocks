#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <TestSupport/Test.h>

// 런타임 가상 텍스처의 크기 계산 시험이다(Docs/Design/VirtualTexture 5.1절). 기대값은 UE
// URuntimeVirtualTexture::GetProducerDescription의 식을 손으로 푼 것이다.
using namespace rocks;
namespace runtime_virtual_texture_values_tests_file {

namespace {

bool HasTiles(uint32 countLog2, double sizeX, double sizeY, int32 bias, int32 columns,
              int32 rows) noexcept {
    RuntimeVirtualTextureValues values;
    values.tileCountLog2 = countLog2;
    return RuntimeVirtualTextureTiles(values, sizeX, sizeY, bias) == IntVec2(columns, rows);
}

const float Infinity = NumericLimits<float>::Max() * 2.0f;

uint32 MaxLevelOf(int32 columns, int32 rows, uint32 removed) noexcept {
    RuntimeVirtualTextureValues values;
    values.removeLowMips = removed;
    return RuntimeVirtualTextureMaxLevel(values, IntVec2(columns, rows));
}

} // namespace

TEST(RuntimeVirtualTexture_TilesFollowTheVolumeAspect) {
    CHECK(HasTiles(8, 1000.0, 1000.0, 0, 256, 256));
    CHECK(HasTiles(8, 4000.0, 1000.0, 0, 256, 64));
    CHECK(HasTiles(8, 1000.0, 4000.0, 0, 64, 256));
    // 비의 log2를 반올림한다: √2 바로 아래와 위다.
    CHECK(HasTiles(8, 1414.0, 1000.0, 0, 256, 256));
    CHECK(HasTiles(8, 1415.0, 1000.0, 0, 256, 128));
    CHECK(HasTiles(8, 1000.0, 2828.0, 0, 128, 256));
    CHECK(HasTiles(8, 1000.0, 2829.0, 0, 64, 256));
    // 짧은 축은 한 칸보다 작아지지 않는다.
    CHECK(HasTiles(3, 100000.0, 1.0, 0, 8, 1));
    // 부호를 보지 않고, 0은 아주 작은 크기로 본다.
    CHECK(HasTiles(4, -2000.0, 1000.0, 0, 16, 8));
    CHECK(HasTiles(4, 0.0, 0.0, 0, 16, 16));
    CHECK(HasTiles(4, 0.0, 1000.0, 0, 1, 16));
}

TEST(RuntimeVirtualTexture_TileBiasStaysInRange) {
    CHECK(HasTiles(8, 2000.0, 1000.0, -2, 64, 32));
    CHECK(HasTiles(8, 2000.0, 1000.0, 2, 1024, 512));
    CHECK(HasTiles(1, 1000.0, 1000.0, -5, 1, 1));
    CHECK(HasTiles(12, 1000.0, 1000.0, 3, 4096, 4096));
    CHECK(HasTiles(8, 1.0, 1.0, NumericLimits<int32>::Lowest(), 1, 1));
    CHECK(HasTiles(8, 1.0, 1.0, NumericLimits<int32>::Max(), 4096, 4096));
}

TEST(RuntimeVirtualTexture_MaxLevelReachesOneTile) {
    CHECK(MaxLevelOf(256, 256, 0) == 8);
    CHECK(MaxLevelOf(64, 256, 0) == 8);
    CHECK(MaxLevelOf(4096, 1, 0) == 12);
    CHECK(MaxLevelOf(1, 1, 0) == 0);
    CHECK(MaxLevelOf(256, 256, 3) == 5);
    CHECK(MaxLevelOf(4, 4, 5) == 0);
}

TEST(RuntimeVirtualTexture_AdaptiveSizes) {
    RuntimeVirtualTextureValues values;
    values.tileCountLog2 = 20;
    CHECK(CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::Range);
    values.isAdaptive = true;
    CHECK(CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::None);
    CHECK(RuntimeVirtualTextureMaxTileCountLog2(values) == 20);
    const IntVec2 largest(1 << 20, 1 << 18);
    CHECK((RuntimeVirtualTextureTiles(values, 4000.0, 1000.0) == largest));
    CHECK((RuntimeVirtualTextureTiles(values, 4000.0, 1000.0, 3) == largest));
    values.tileCountLog2 = 21;
    CHECK(CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::Range);

    struct Row {
        uint32 columnsLog2;
        uint32 rowsLog2;
        uint32 cellLevels;
    };
    // UE GetPageTableSize가 바뀌는 자리의 앞뒤다. 긴 축이 정한다.
    const Row rows[] = {{0, 0, 0},   {10, 10, 0}, {11, 11, 8},  {11, 0, 8},  {3, 14, 8},
                        {15, 15, 9}, {17, 17, 9}, {18, 18, 10}, {20, 20, 10}};
    for (const Row& row : rows) {
        const IntVec2 tiles(1 << row.columnsLog2, 1 << row.rowsLog2);
        CHECK(AdaptiveVirtualTextureCellLevels(tiles) == row.cellLevels);
    }

    // 거친 level을 빼도 칸 전체가 한 타일인 level은 남는다. 칸으로 나누지 않으면 그대로 뺀다.
    values.removeLowMips = 5;
    CHECK(RuntimeVirtualTextureMaxLevel(values, IntVec2(1 << 11, 1 << 11)) == 8);
    CHECK(RuntimeVirtualTextureMaxLevel(values, IntVec2(1 << 14, 1 << 9)) == 9);
    CHECK(RuntimeVirtualTextureMaxLevel(values, IntVec2(1 << 10, 1 << 10)) == 5);
    CHECK(RuntimeVirtualTextureMaxLevel(values, IntVec2(1 << 20, 1)) == 15);
    values.isAdaptive = false;
    CHECK(RuntimeVirtualTextureMaxLevel(values, IntVec2(1 << 11, 1 << 11)) == 6);
}

TEST(RuntimeVirtualTexture_PriorityAndLayersFollowTheContent) {
    struct Row {
        VirtualTextureContent content;
        VirtualTexturePriority priority;
        uint32 layers;
    };
    const Row rows[] = {
        {VirtualTextureContent::BaseColor, VirtualTexturePriority::High, 1},
        {VirtualTextureContent::Mask4, VirtualTexturePriority::BelowNormal, 1},
        {VirtualTextureContent::BaseColorNormalRoughness, VirtualTexturePriority::High, 2},
        {VirtualTextureContent::BaseColorNormalSpecular, VirtualTexturePriority::High, 2},
        {VirtualTextureContent::BaseColorNormalSpecularYCoCg, VirtualTexturePriority::High, 3},
        {VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg, VirtualTexturePriority::High, 3},
        {VirtualTextureContent::WorldHeight, VirtualTexturePriority::Low, 1},
        {VirtualTextureContent::Displacement, VirtualTexturePriority::Lower, 1},
    };
    for (const Row& row : rows) {
        RuntimeVirtualTextureValues values;
        values.content = row.content;
        // 스위치가 꺼졌으면 고른 값을 보지 않는다.
        values.customPriority = VirtualTexturePriority::Highest;
        CHECK(RuntimeVirtualTexturePriority(values) == row.priority);
        CHECK(RuntimeVirtualTextureLayerCount(row.content) == row.layers);
        values.useCustomPriority = true;
        CHECK(RuntimeVirtualTexturePriority(values) == VirtualTexturePriority::Highest);
    }

    CHECK(RuntimeVirtualTextureLayerCount(static_cast<VirtualTextureContent>(8)) == 0);
}

TEST(RuntimeVirtualTexture_CheckNamesTheFirstIssue) {
    const auto issueOf = [](auto edit) noexcept {
        RuntimeVirtualTextureValues values;
        edit(values);
        return CheckRuntimeVirtualTexture(values);
    };
    using Values = RuntimeVirtualTextureValues;
    using Issue = RuntimeVirtualTextureIssue;
    CHECK(issueOf([](Values&) noexcept {}) == Issue::None);
    CHECK(issueOf([](Values& values) noexcept {
              values.tileCountLog2 = 12;
              values.removeLowMips = 5;
          }) == Issue::None);
    CHECK(issueOf([](Values& values) noexcept { values.tileCountLog2 = 13; }) == Issue::Range);
    CHECK(issueOf([](Values& values) noexcept { values.removeLowMips = 6; }) == Issue::Range);
    CHECK(issueOf([](Values& values) noexcept {
              values.content = static_cast<VirtualTextureContent>(8);
          }) == Issue::Value);
    CHECK(issueOf([](Values& values) noexcept {
              values.tileSize = static_cast<VirtualTextureTileSize>(32);
          }) == Issue::Value);
    CHECK(issueOf([](Values& values) noexcept {
              values.tileBorder = static_cast<VirtualTextureTileBorder>(3);
          }) == Issue::Value);
    // 쓰지 않는 칸이어도 목록에 없는 값은 받지 않는다.
    CHECK(issueOf([](Values& values) noexcept {
              values.customPriority = static_cast<VirtualTexturePriority>(8);
          }) == Issue::Value);
    CHECK(issueOf([](Values& values) noexcept { values.customMaterialData.w = Infinity; }) ==
          Issue::CustomData);
    CHECK(issueOf([](Values& values) noexcept {
              values.customMaterialData.x = Infinity;
              values.tileCountLog2 = 40;
          }) == Issue::Range);
    for (Issue issue : {Issue::None, Issue::Range, Issue::Value, Issue::CustomData}) {
        CHECK(StringView(RuntimeVirtualTextureIssueName(issue)) != StringView("Unknown"));
    }
}

} // namespace runtime_virtual_texture_values_tests_file
