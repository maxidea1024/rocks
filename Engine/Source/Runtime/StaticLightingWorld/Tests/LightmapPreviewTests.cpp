#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/Memory.h>

#include "LightmapPreviewFixture.h"

// 굽는 중의 미리보기 그림의 시험이다(Docs/Design/Ignis 14.20.6절): 검사, 바뀐 자리, 복사.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace lightmap_preview_tests {

using namespace rocks::lightmap_preview_test;

struct PreviewCase {
    PreviewCase() noexcept : desc(allocator) {
    }

    bool AddAtlas(uint32 width, uint32 height) noexcept {
        return desc.atlases.TryPushBack(LightmapPreviewDesc::AtlasSize{width, height}).IsOk();
    }

    bool AddEntry(uint64 key, uint32 lod, uint32 atlas = 0) noexcept {
        LightmapPreviewEntry entry(allocator);
        entry.key = PreviewKey(key);
        entry.lod = lod;
        entry.atlas = atlas;
        return desc.entries.TryPushBack(Move(entry)).IsOk();
    }

    ErrorCode Make() noexcept {
        auto made = LightmapPreview::Create(allocator, Move(desc));
        if (!made) {
            return made.Error();
        }

        preview = Move(made.Value());
        return ErrorCode::None;
    }

    SystemAllocator allocator;
    LightmapPreviewDesc desc;
    UniquePtr<LightmapPreview> preview;
};

TEST(StaticLightingWorld_PreviewChecksItsShape) {
    {
        PreviewCase preview;
        REQUIRE(preview.AddAtlas(0, 4));
        CHECK(preview.Make() == ErrorCode::InvalidArgument);
    }
    {
        PreviewCase preview;
        REQUIRE((preview.AddAtlas(4, 4) && preview.AddEntry(1, 0, 1)));
        CHECK(preview.Make() == ErrorCode::InvalidArgument);
    }
    {
        // 같은 항목이 두 번 있다.
        PreviewCase preview;
        REQUIRE((preview.AddAtlas(4, 4) && preview.AddEntry(1, 0) && preview.AddEntry(1, 0)));
        CHECK(preview.Make() == ErrorCode::InvalidArgument);
    }
    {
        PreviewCase preview;
        REQUIRE((preview.AddAtlas(4, 4) && preview.AddEntry(2, 0) && preview.AddEntry(1, 0)));
        CHECK(preview.Make() == ErrorCode::InvalidArgument);
    }
    {
        PreviewCase preview;
        REQUIRE((preview.desc.staticLights.TryPushBack(PreviewKey(2)) &&
                 preview.desc.staticLights.TryPushBack(PreviewKey(1))));
        CHECK(preview.Make() == ErrorCode::InvalidArgument);
    }

    // 상한은 그림의 크기로 잰다. 딱 맞으면 된다.
    for (const bool hasSkyOcclusion : {false, true}) {
        const uint64 bytes = 6 * 4 * (hasSkyOcclusion ? 20 : 16);
        for (const uint64 maximum : {bytes, bytes - 1}) {
            PreviewCase preview;
            preview.desc.hasSkyOcclusion = hasSkyOcclusion;
            preview.desc.maximumBytes = maximum;
            REQUIRE(preview.AddAtlas(6, 4));
            CHECK(LightmapPreview::ImageBytes(preview.desc) == bytes);
            CHECK(preview.Make() ==
                  (maximum == bytes ? ErrorCode::None : ErrorCode::CapacityExceeded));
        }
    }
}

TEST(StaticLightingWorld_PreviewFindsEntries) {
    PreviewCase preview;
    REQUIRE((preview.AddAtlas(4, 4) && preview.AddEntry(1, 0) && preview.AddEntry(1, 2) &&
             preview.AddEntry(5, 1)));
    REQUIRE((preview.desc.staticLights.TryPushBack(PreviewKey(3)) &&
             preview.desc.staticLights.TryPushBack(PreviewKey(8))));
    REQUIRE(preview.Make() == ErrorCode::None);
    const LightmapPreview& made = *preview.preview;
    CHECK(made.Serial() != 0u);
    PreviewCase other;
    REQUIRE((other.AddAtlas(4, 4) && other.Make() == ErrorCode::None));
    CHECK(other.preview->Serial() > made.Serial());
    CHECK((made.FindEntry(PreviewKey(1), 0) == 0u && made.FindEntry(PreviewKey(1), 2) == 1u));
    CHECK(made.FindEntry(PreviewKey(5), 1) == 2u);
    CHECK((made.FindEntry(PreviewKey(1), 1) == 3u && made.FindEntry(PreviewKey(5), 2) == 3u));
    CHECK((made.FindEntry(PreviewKey(0), 0) == 3u && made.FindEntry(PreviewKey(9), 0) == 3u));
    CHECK((made.HasStaticLight(PreviewKey(3)) && made.HasStaticLight(PreviewKey(8))));
    CHECK((!made.HasStaticLight(PreviewKey(4)) && !made.HasStaticLight(PreviewKey(9))));
}

TEST(StaticLightingWorld_PreviewRefusesWrongTiles) {
    PreviewCase preview;
    preview.desc.hasSkyOcclusion = true;
    REQUIRE(preview.AddAtlas(8, 4));
    REQUIRE(preview.Make() == ErrorCode::None);
    LightmapPreview& made = *preview.preview;
    Float16 texel[2 * LightmapPreview::CoefficientChannels];
    Color sky[2];
    const Span<const Float16> values(texel, 2 * LightmapPreview::CoefficientChannels);
    const auto write = [&](const LightmapPreviewRegion& region) noexcept {
        return made.Write(region, values, values, Span<const Color>(sky, 2)).Error();
    };
    CHECK(write(LightmapPreviewRegion{1, 0, 0, 2, 1}) == ErrorCode::InvalidArgument);
    CHECK(write(LightmapPreviewRegion{0, 7, 0, 2, 1}) == ErrorCode::InvalidArgument);
    CHECK(write(LightmapPreviewRegion{0, 0, 3, 1, 2}) == ErrorCode::InvalidArgument);
    CHECK(write(LightmapPreviewRegion{0, 0xffffffffu, 0, 2, 1}) == ErrorCode::InvalidArgument);
    CHECK(write(LightmapPreviewRegion{0, 0, 0, 2, 2}) == ErrorCode::InvalidArgument);
    CHECK(write(LightmapPreviewRegion{0, 0, 0, 0, 0}) == ErrorCode::InvalidArgument);
    // 하늘 가림을 굽는 장면이면 그것도 있어야 한다.
    CHECK(made.Write(LightmapPreviewRegion{0, 0, 0, 2, 1}, values, values, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(made.ChangedBlocks() == 0u);
    CHECK(made.Write(LightmapPreviewRegion{0, 6, 3, 2, 1}, values, values,
                     Span<const Color>(sky, 2)));
    CHECK(made.ChangedBlocks() == 1u);
}

// 바뀐 자리만, 블록 경계로 나뉘어 나온다. 값은 쓴 그대로다.
TEST(StaticLightingWorld_PreviewGivesChangedBlocks) {
    PreviewCase preview;
    preview.desc.hasSkyOcclusion = true;
    REQUIRE((preview.AddAtlas(70, 40) && preview.AddAtlas(130, 65)));
    REQUIRE(preview.Make() == ErrorCode::None);
    LightmapPreview& made = *preview.preview;
    CHECK(made.BlockCount() == 2u + 3u * 2u);
    LightmapPreviewRegion region;
    CHECK(!made.TakeChanged(region));

    REQUIRE((WritePreview(made, LightmapPreviewRegion{0, 60, 10, 8, 5}) &&
             WritePreview(made, LightmapPreviewRegion{1, 128, 64, 2, 1}) &&
             // 같은 블록의 두 자리는 둘을 덮는 사각형 하나가 된다.
             WritePreview(made, LightmapPreviewRegion{1, 3, 4, 2, 2}) &&
             WritePreview(made, LightmapPreviewRegion{1, 10, 20, 1, 1})));
    CHECK(made.ChangedBlocks() == 4u);
    const LightmapPreviewRegion expected[] = {
        {0, 60, 10, 4, 5}, {0, 64, 10, 4, 5}, {1, 3, 4, 8, 17}, {1, 128, 64, 2, 1}};
    for (const LightmapPreviewRegion& wanted : expected) {
        REQUIRE(made.TakeChanged(region));
        CHECK(region == wanted);
    }

    CHECK((!made.TakeChanged(region) && made.ChangedBlocks() == 0u));
    // 다시 넣은 자리는 다시 나온다.
    made.ReturnChanged(expected[1]);
    REQUIRE(made.TakeChanged(region));
    CHECK(region == expected[1]);

    constexpr usize Texels = 4 * 5;
    uint8 coefficients[Texels * LightmapPreview::CoefficientTexelBytes];
    uint8 sky[Texels * 4];
    made.CopySkyOcclusion(region, Span<uint8>(sky, sizeof(sky)));
    for (uint32 half = 0; half < 2; ++half) {
        made.CopyCoefficients(region, half, Span<uint8>(coefficients, sizeof(coefficients)));
        for (uint32 y = 0; y < region.height; ++y) {
            for (uint32 x = 0; x < region.width; ++x) {
                const usize texel = static_cast<usize>(y) * region.width + x;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    uint16 bits = 0;
                    platform::MemoryCopy(&bits,
                                         coefficients +
                                             texel * LightmapPreview::CoefficientTexelBytes +
                                             channel * sizeof(bits),
                                         sizeof(bits));
                    CHECK(bits == PreviewTexelBits(0, region.x + x, region.y + y, half, channel));
                    CHECK(sky[texel * 4 + channel] ==
                          static_cast<uint8>(
                              PreviewTexelBits(0, region.x + x, region.y + y, 2, channel)));
                }
            }
        }
    }

    made.MarkAllChanged();
    CHECK(made.ChangedBlocks() == made.BlockCount());
}

// 앞의 자리가 쉬지 않고 바뀌어도 뒤의 자리가 나온다. BlockCount개를 지나면 그때 바뀌어 있던 자리는
// 모두 나왔다.
TEST(StaticLightingWorld_PreviewDoesNotStarveBlocks) {
    constexpr uint32 Columns = 6;
    PreviewCase preview;
    REQUIRE(preview.AddAtlas(Columns * LightmapPreview::BlockSize, 1));
    REQUIRE(preview.Make() == ErrorCode::None);
    LightmapPreview& made = *preview.preview;
    REQUIRE(WriteWholePreview(made));
    const uint64 start = made.PassedBlocks();
    bool isSeen[Columns] = {};
    while (made.PassedBlocks() - start < made.BlockCount()) {
        LightmapPreviewRegion region;
        REQUIRE(made.TakeChanged(region));
        isSeen[region.x / LightmapPreview::BlockSize] = true;
        // 방금 나온 자리와 첫 자리가 다시 바뀐다.
        REQUIRE((WritePreview(made, region) &&
                 WritePreview(made, LightmapPreviewRegion{0, 0, 0, 1, 1})));
    }

    for (const bool seen : isSeen) {
        CHECK(seen);
    }
}

// 막대는 올리는 값에만 덧그린다. 감추거나 줄이면 그 자리에 원래 값이 다시 나온다.
TEST(StaticLightingWorld_PreviewDrawsBars) {
    constexpr uint16 BarBits = 0x7000;
    constexpr uint32 Width = 130;
    constexpr uint32 Height = 8;
    PreviewCase preview;
    REQUIRE(preview.AddAtlas(Width, Height));
    for (uint32 half = 0; half < 2; ++half) {
        for (uint32 channel = 0; channel < 4; ++channel) {
            preview.desc.barTexel[half][channel] =
                Float16::FromBits(static_cast<uint16>(BarBits + 4 * half + channel));
        }
    }

    REQUIRE(preview.Make() == ErrorCode::None);
    LightmapPreview& made = *preview.preview;
    REQUIRE(WriteWholePreview(made));
    LightmapPreviewRegion region;
    while (made.TakeChanged(region)) {
    }

    // 바뀐 자리가 changed칸이고, 그 가운데 x가 [60, end)인 아래 두 줄만 막대다.
    const auto check = [&](uint32 changed, uint32 end) noexcept {
        uint32 seen = 0;
        while (made.TakeChanged(region)) {
            uint8 bytes[Width * Height * LightmapPreview::CoefficientTexelBytes];
            const usize size = region.TexelCount() * LightmapPreview::CoefficientTexelBytes;
            for (uint32 half = 0; half < 2; ++half) {
                made.CopyCoefficients(region, half, Span<uint8>(bytes, size));
                for (usize index = 0; index < size / sizeof(uint16); ++index) {
                    uint16 bits = 0;
                    platform::MemoryCopy(&bits, bytes + index * sizeof(bits), sizeof(bits));
                    const auto texel = static_cast<uint32>(index / 4);
                    const auto channel = static_cast<uint32>(index % 4);
                    const uint32 x = region.x + texel % region.width;
                    const uint32 y = region.y + texel / region.width;
                    const bool isBar = y >= 6 && x >= 60 && x < end;
                    CHECK(bits == (isBar ? BarBits + 4 * half + channel
                                         : PreviewTexelBits(0, x, y, half, channel)));
                }
            }

            seen += static_cast<uint32>(region.TexelCount());
        }

        CHECK(seen == changed);
    };
    const LightmapPreviewRegion place{0, 60, 6, 70, 2};
    // 감춘 동안에는 자리만 적는다. 블록 둘에 걸친다.
    REQUIRE(made.SetBar(place, 7));
    CHECK(made.ChangedBlocks() == 0u);
    made.ShowBars(true);
    check(14, 67);
    made.ShowBars(true);
    CHECK(made.ChangedBlocks() == 0u);
    // 같은 폭이면 다시 올리지 않는다.
    REQUIRE((made.SetBar(place, 7) && made.ChangedBlocks() == 0u));
    REQUIRE(made.SetBar(place, 70));
    check(140, Width);
    // 막대가 있는 자리의 그림이 바뀌어도 막대가 남는다.
    REQUIRE(WritePreview(made, LightmapPreviewRegion{0, 58, 5, 6, 3}));
    check(18, Width);
    made.ShowBars(false);
    check(140, 0);
    made.ShowBars(true);
    check(140, Width);
    REQUIRE(made.SetBar(place, 0));
    check(140, 0);
    CHECK(made.SetBar(place, 71).Error() == ErrorCode::InvalidArgument);
    CHECK(made.SetBar(LightmapPreviewRegion{0, 61, 6, 70, 2}, 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(made.ChangedBlocks() == 0u);
}

TEST(StaticLightingWorld_PreviewKeepsChangedMeshes) {
    PreviewCase preview;
    FailingAllocator allocator(preview.allocator);
    REQUIRE(preview.AddAtlas(4, 4));
    auto created = LightmapPreview::Create(allocator, Move(preview.desc));
    REQUIRE(created);
    LightmapPreview& made = *created.Value();
    const AssetId meshes[] = {AssetId{Guid{1, 2}}, AssetId{Guid{1, 3}}, AssetId{Guid{2, 1}}};
    const Span<const AssetId> all(meshes);
    CHECK((made.ChangedMeshesRevision() == 0u && !made.IsChangedMesh(meshes[0])));

    REQUIRE(made.SetChangedMeshes(all.Slice(0, 2)));
    CHECK((made.IsChangedMesh(meshes[0]) && made.IsChangedMesh(meshes[1])));
    CHECK((!made.IsChangedMesh(meshes[2]) && !made.IsChangedMesh(AssetId{})));
    CHECK(made.ChangedMeshesRevision() == 1u);
    // 같은 목록은 다시 묻게 하지 않는다.
    REQUIRE(made.SetChangedMeshes(all.Slice(0, 2)));
    CHECK(made.ChangedMeshesRevision() == 1u);

    // 틀린 순서, 겹침, 할당 실패는 앞의 목록을 남긴다.
    const AssetId unordered[] = {meshes[2], meshes[0]};
    const AssetId repeated[] = {meshes[2], meshes[2]};
    CHECK(made.SetChangedMeshes(Span<const AssetId>(unordered)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(made.SetChangedMeshes(Span<const AssetId>(repeated)).Error() ==
          ErrorCode::InvalidArgument);
    allocator.failAt = allocator.allocations + 1;
    CHECK(made.SetChangedMeshes(all).Error() == ErrorCode::OutOfMemory);
    CHECK((made.IsChangedMesh(meshes[0]) && !made.IsChangedMesh(meshes[2])));
    CHECK(made.ChangedMeshesRevision() == 1u);

    // 메시를 되돌렸다.
    REQUIRE(made.SetChangedMeshes(all.Slice(1, 1)));
    CHECK((!made.IsChangedMesh(meshes[0]) && made.IsChangedMesh(meshes[1])));
    REQUIRE(made.SetChangedMeshes({}));
    CHECK((!made.IsChangedMesh(meshes[1]) && made.ChangedMeshesRevision() == 3u));
}

TEST(StaticLightingWorld_PreviewKeepsItsLevels) {
    PreviewCase preview;
    FailingAllocator allocator(preview.allocator);
    REQUIRE(preview.AddAtlas(4, 4));
    auto created = LightmapPreview::Create(allocator, Move(preview.desc));
    REQUIRE(created);
    LightmapPreview& made = *created.Value();
    CHECK(made.Levels().IsEmpty());
    const ObjectHandle levels[2] = {};
    REQUIRE(made.SetLevels(Span<const ObjectHandle>(levels)));
    CHECK(made.Levels().Size() == 2u);
    allocator.failAt = allocator.allocations + 1;
    CHECK(made.SetLevels(Span<const ObjectHandle>(levels, 1)).Error() == ErrorCode::OutOfMemory);
    CHECK(made.Levels().Size() == 2u);
    REQUIRE(made.SetLevels({}));
    CHECK(made.Levels().IsEmpty());
}

} // namespace lightmap_preview_tests

#endif
