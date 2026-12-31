// 미리보기 tile을 CPU 그림에 쓰는 규칙의 시험이다(Docs/Design/Ignis 14.20.7절): 할당의 테두리,
// 테두리뿐인 tile, 안쪽이 없는 할당, 하늘 가림, 막대의 자리.
#include "../Private/Preview/PreviewTileWriter.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>
#include <TestSupport/Test.h>
#include <string.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::preview_tile_writer_tests_file {

namespace {

using bake_preview::PreviewTileWriter;
using ignis::BakePreviewTile;
using ignis::BakeTexelRect;

constexpr uint32 AtlasSize = 128;
constexpr uint32 PlaceX = 8;
constexpr uint32 PlaceY = 4;
constexpr uint32 TargetSamples = 100;
constexpr usize Channels = ignis::BakePreviewChannels;

uint8 SkyOf(uint32 x, uint32 y) noexcept {
    return static_cast<uint8>(1 + x + y * 3);
}

uint16 ColorOf(uint32 x, uint32 y, usize channel) noexcept {
    return static_cast<uint16>(1 + x + y * AtlasSize + channel * 0x4000);
}

struct WriterRig {
    WriterRig() noexcept {
        LightmapPreviewDesc desc(allocator);
        desc.hasSkyOcclusion = true;
        // 막대의 색이다. 쓰는 값과 겹치지 않는다.
        desc.barTexel[0][0] = Float16::FromBits(BarBits);
        CHECK(desc.atlases.TryPushBack(LightmapPreviewDesc::AtlasSize{AtlasSize, AtlasSize}));
        auto made = LightmapPreview::Create(allocator, Move(desc), 1);
        CHECK(made);
        preview = Move(made.Value());
        preview->ShowBars(true);
        placement.atlas = 0;
        placement.x = PlaceX;
        placement.y = PlaceY;
    }

    BakePreviewTile MakeTile(const BakeTexelRect& rect, uint32 samples = TargetSamples) noexcept {
        BakePreviewTile tile(allocator);
        tile.rect = rect;
        tile.sampleCount = samples;
        for (uint32 y = rect.y; y < rect.y + rect.height; ++y) {
            for (uint32 x = rect.x; x < rect.x + rect.width; ++x) {
                CHECK(tile.skyOcclusion.TryPushBack(Color(SkyOf(x, y), 0, 0, 0)));
                for (usize channel = 0; channel < Channels; ++channel) {
                    const auto value = Float16::FromBits(ColorOf(x, y, channel));
                    CHECK((tile.color.TryPushBack(value) && tile.direction.TryPushBack(value)));
                }
            }
        }

        return tile;
    }

    bool Write(const BakePreviewTile& tile, uint32 side) noexcept {
        return writer.Write(tile, placement, side, TargetSamples, *preview).IsOk();
    }

    // atlas의 (x, y)에 지금 올라갈 첫 채널과 하늘 가림이다.
    uint16 ColorAt(uint32 x, uint32 y) noexcept {
        uint8 bytes[LightmapPreview::CoefficientTexelBytes];
        preview->CopyCoefficients(LightmapPreviewRegion{0, x, y, 1, 1}, 0, Span<uint8>(bytes));
        uint16 bits = 0;
        memcpy(&bits, bytes, sizeof(bits));
        return bits;
    }

    uint8 SkyAt(uint32 x, uint32 y) noexcept {
        uint8 bytes[4];
        preview->CopySkyOcclusion(LightmapPreviewRegion{0, x, y, 1, 1}, Span<uint8>(bytes));
        return bytes[0];
    }

    // 할당의 texel (x, y)가 (fromX, fromY)의 값을 가졌는지다.
    bool IsFrom(uint32 x, uint32 y, uint32 fromX, uint32 fromY) noexcept {
        return ColorAt(PlaceX + x, PlaceY + y) == ColorOf(fromX, fromY, 0) &&
               SkyAt(PlaceX + x, PlaceY + y) == SkyOf(fromX, fromY);
    }

    static constexpr uint16 BarBits = 0x7000;

    SystemAllocator allocator;
    UniquePtr<LightmapPreview> preview;
    ignis::LightmapAtlasPlacement placement;
    PreviewTileWriter writer;
};

} // namespace

// tile 넷이 저마다 자기에게 닿은 테두리를 안쪽 값으로 채운다. 할당 밖은 그대로다.
TEST(PreviewTileWriter_FillsBorderFromInside) {
    constexpr uint32 Side = 65;
    WriterRig rig;
    // 오른쪽과 아래 tile은 테두리뿐이라 쓰지 않는다. 그 테두리는 이웃 tile의 것이다.
    REQUIRE(rig.Write(rig.MakeTile({64, 0, 1, 64}), Side));
    REQUIRE(rig.Write(rig.MakeTile({0, 64, 64, 1}), Side));
    REQUIRE(rig.Write(rig.MakeTile({64, 64, 1, 1}), Side));
    CHECK(rig.ColorAt(PlaceX + 64, PlaceY + 10) == 0);
    REQUIRE(rig.Write(rig.MakeTile({0, 0, 64, 64}), Side));
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            CHECK(rig.IsFrom(x, y, math::Clamp(x, 1u, Side - 2), math::Clamp(y, 1u, Side - 2)));
        }
    }

    CHECK((rig.ColorAt(PlaceX - 1, PlaceY) == 0 && rig.ColorAt(PlaceX, PlaceY - 1) == 0));
    CHECK((rig.ColorAt(PlaceX + Side, PlaceY) == 0 && rig.ColorAt(PlaceX, PlaceY + Side) == 0));
}

// 안쪽이 없는 할당은 받은 그대로 쓴다.
TEST(PreviewTileWriter_KeepsTinyAllocations) {
    for (const uint32 side : {1u, 2u}) {
        WriterRig rig;
        REQUIRE(rig.Write(rig.MakeTile({0, 0, side, side}, 1), side));
        CHECK((rig.IsFrom(0, 0, 0, 0) && rig.IsFrom(side - 1, side - 1, side - 1, side - 1)));
    }
}

// 막대는 안쪽의 아래 두 줄이다. 작은 할당과 다 쌓은 tile에는 없다.
TEST(PreviewTileWriter_DrawsBarsInsideTheTile) {
    constexpr uint32 Side = 18;
    WriterRig rig;
    REQUIRE(rig.Write(rig.MakeTile({0, 0, Side, Side}, TargetSamples / 2), Side));
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const bool isBar = (y == 15 || y == 16) && x >= 1 && x < 9;
            CHECK((rig.ColorAt(PlaceX + x, PlaceY + y) == WriterRig::BarBits) == isBar);
        }
    }

    REQUIRE(rig.Write(rig.MakeTile({0, 0, Side, Side}), Side));
    CHECK(rig.IsFrom(4, 15, 4, 15));
    REQUIRE(rig.Write(rig.MakeTile({0, 0, Side - 1, Side - 1}, TargetSamples / 2), Side - 1));
    CHECK(rig.IsFrom(4, 15, 4, 15));
}

// 크기가 맞지 않는 값과 atlas 밖의 자리는 거부하고 그림을 바꾸지 않는다.
TEST(PreviewTileWriter_RejectsWrongSizes) {
    WriterRig rig;
    BakePreviewTile tile = rig.MakeTile({0, 0, 8, 8});
    REQUIRE(tile.color.TryPopBack());
    CHECK(!rig.Write(tile, 8));
    BakePreviewTile sky = rig.MakeTile({0, 0, 8, 8});
    REQUIRE(sky.skyOcclusion.TryPopBack());
    CHECK(!rig.Write(sky, 8));
    rig.placement.x = AtlasSize - 4;
    CHECK(!rig.Write(rig.MakeTile({0, 0, 8, 8}), 8));
    rig.placement.x = PlaceX;
    CHECK(rig.ColorAt(PlaceX + 2, PlaceY + 2) == 0);
    CHECK(rig.Write(rig.MakeTile({0, 0, 8, 8}), 8));
}

} // namespace rocks::preview_tile_writer_tests_file

#endif
