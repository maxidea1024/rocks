// 라이트맵 atlas 시험(Docs/Design/Ignis 14.15.9·14.15.10절): 할당을 나눠 담는 배치와 좌표, mip
// 평균과 빈 texel 채우기, 할당의 층을 텍스처 원본에 옮기는 자리를 본다.
#include <Base/Checked.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Atlas/GenerateLightmapMips.h>
#include <IgnisCore/Atlas/LightmapAtlasBuilder.h>
#include <IgnisCore/Atlas/PackLightmapAtlases.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::lightmap_atlas_tests_file {

namespace {

constexpr uint32 Layers = BakedHighQualityLayer | BakedLowQualityLayer;
constexpr uint32 MaxWidth = 64;

LightmapAtlasRequest RequestOf(uint32 width, uint32 height, uint32 level = 0,
                               uint32 layers = Layers) noexcept {
    return LightmapAtlasRequest{width, height, layers, level};
}

bool Overlaps(const LightmapAtlasRequest& left, const LightmapAtlasPlacement& leftAt,
              const LightmapAtlasRequest& right, const LightmapAtlasPlacement& rightAt) noexcept {
    return leftAt.atlas == rightAt.atlas && leftAt.x < rightAt.x + right.width &&
           rightAt.x < leftAt.x + left.width && leftAt.y < rightAt.y + right.height &&
           rightAt.y < leftAt.y + left.height;
}

// 모든 할당이 겹치지 않고 4 texel 정렬로 자기 Level의 atlas 안에 있다.
bool IsValidLayout(Span<const LightmapAtlasRequest> requests,
                   const LightmapAtlasLayout& layout) noexcept {
    for (const LightmapAtlasSize& atlas : layout.atlases) {
        if (atlas.width != atlas.height * 2 || !IsPowerOfTwo(atlas.width)) {
            return false;
        }
    }

    for (usize index = 0; index < requests.Size(); ++index) {
        const LightmapAtlasRequest& request = requests[index];
        const LightmapAtlasPlacement& placement = layout.placements[index];
        if (placement.atlas >= layout.atlases.Size()) {
            return false;
        }

        const LightmapAtlasSize& atlas = layout.atlases[placement.atlas];
        if (placement.x % 4 != 0 || placement.y % 4 != 0 ||
            placement.x + request.width > atlas.width ||
            placement.y + request.height > atlas.height || atlas.level != request.level ||
            atlas.group != request.group || (atlas.layers & request.layers) != request.layers) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (Overlaps(request, placement, requests[other], layout.placements[other])) {
                return false;
            }
        }
    }

    return true;
}

// level의 atlas가 두 배치에서 같은 순서와 크기인지다.
bool HasSameAtlases(const LightmapAtlasLayout& left, const LightmapAtlasLayout& right,
                    uint32 level) noexcept {
    const auto next = [level](const LightmapAtlasLayout& layout, usize from) noexcept {
        while (from < layout.atlases.Size() && layout.atlases[from].level != level) {
            ++from;
        }

        return from;
    };
    usize leftAt = next(left, 0);
    usize rightAt = next(right, 0);
    while (leftAt < left.atlases.Size() && rightAt < right.atlases.Size()) {
        if (left.atlases[leftAt].width != right.atlases[rightAt].width) {
            return false;
        }

        leftAt = next(left, leftAt + 1);
        rightAt = next(right, rightAt + 1);
    }

    return leftAt == left.atlases.Size() && rightAt == right.atlases.Size();
}

ErrorCode Pack(Span<const LightmapAtlasRequest> requests, LightmapAtlasLayout& layout,
               uint32 maxWidth = MaxWidth) noexcept {
    return PackLightmapAtlases(requests, maxWidth, layout);
}

// mip 0만 채운 그림과 그 덮음이다.
struct ColorImage {
    ColorImage(Allocator& allocator, uint32 width, uint32 height) noexcept
        : chain(width, height), texels(allocator), mapped(allocator) {
        CHECK(static_cast<bool>(texels.TryResize(chain.TexelCount() * 4)));
        CHECK(static_cast<bool>(mapped.TryResize(chain.LevelAt(0).TexelCount())));
    }

    // 네 byte를 value, value + 1, value + 2, 255로 둔다.
    void Set(uint32 x, uint32 y, uint8 value) noexcept {
        const usize texel = static_cast<usize>(y) * chain.LevelAt(0).width + x;
        mapped[texel] = 1;
        for (uint32 channel = 0; channel < 3; ++channel) {
            texels[texel * 4 + channel] = static_cast<uint8>(value + channel);
        }

        texels[texel * 4 + 3] = 255;
    }

    uint8 At(uint32 mip, uint32 x, uint32 y, uint32 channel = 0) const noexcept {
        const LightmapMipChain::Level& level = chain.LevelAt(mip);
        return texels[(level.offset + static_cast<usize>(y) * level.width + x) * 4 + channel];
    }

    ErrorCode Generate(Allocator& allocator) noexcept {
        return GenerateLightmapMips(chain, texels.View(), mapped.View(), allocator);
    }

    LightmapMipChain chain;
    Array<uint8> texels;
    Array<uint8> mapped;
};

} // namespace

// 넓은 것부터 놓는다. 64 × 32 안에서 손으로 푼 자리다.
TEST(LightmapAtlas_PacksSmallExample) {
    SystemAllocator allocator;
    const LightmapAtlasRequest requests[] = {RequestOf(8, 8), RequestOf(16, 16), RequestOf(15, 13),
                                             RequestOf(4, 4), RequestOf(0, 0, 0, 0)};
    LightmapAtlasLayout layout(allocator);
    REQUIRE(Pack(requests, layout) == ErrorCode::None);
    REQUIRE(layout.atlases.Size() == 1);
    CHECK(layout.atlases[0].width == 64);
    CHECK(layout.atlases[0].height == 32);
    CHECK(layout.atlases[0].layers == Layers);

    // 16 × 16 둘은 번호 순서다. 처음 것 때문에 32 × 16이 되고 둘째는 그 안의 오른쪽에 든다.
    const LightmapAtlasPlacement& first = layout.placements[1];
    const LightmapAtlasPlacement& second = layout.placements[2];
    CHECK((first.x == 0 && first.y == 0));
    CHECK((second.x == 16 && second.y == 0));
    // 남은 자리가 32 × 16 밖이라 atlas를 키운다. 트리의 앞쪽 잎부터 본다.
    CHECK((layout.placements[0].x == 0 && layout.placements[0].y == 16));
    CHECK((layout.placements[3].x == 8 && layout.placements[3].y == 16));
    CHECK(layout.placements[4].atlas == BakeNoIndex);
    CHECK(IsValidLayout(Span<const LightmapAtlasRequest>(requests, 4), layout));
}

TEST(LightmapAtlas_GrowsOnlyAsNeeded) {
    SystemAllocator allocator;
    LightmapAtlasLayout layout(allocator);
    const LightmapAtlasRequest tiny[] = {RequestOf(1, 2)};
    REQUIRE(Pack(tiny, layout) == ErrorCode::None);
    REQUIRE(layout.atlases.Size() == 1);
    CHECK((layout.atlases[0].width == 8 && layout.atlases[0].height == 4));

    const LightmapAtlasRequest pair[] = {RequestOf(16, 16), RequestOf(16, 16)};
    REQUIRE(Pack(pair, layout) == ErrorCode::None);
    REQUIRE(layout.atlases.Size() == 1);
    CHECK((layout.atlases[0].width == 32 && layout.atlases[0].height == 16));
}

TEST(LightmapAtlas_PacksRandomSizes) {
    SystemAllocator allocator;
    constexpr uint32 Count = 300;
    constexpr uint32 LevelCount = 3;
    for (const uint32 seed : {1u, 2u, 3u}) {
        RandomStream random(seed);
        Array<LightmapAtlasRequest> requests(allocator);
        for (uint32 index = 0; index < Count; ++index) {
            // 가끔 atlas보다 큰 것이 섞인다.
            const uint32 limit = index % 50 == 0 ? 100 : 40;
            REQUIRE(requests.TryPushBack(RequestOf(1 + random.NextUInt32() % limit,
                                                   1 + random.NextUInt32() % limit,
                                                   random.NextUInt32() % LevelCount)));
        }

        LightmapAtlasLayout layout(allocator);
        REQUIRE(Pack(requests.View(), layout) == ErrorCode::None);
        CHECK(IsValidLayout(requests.View(), layout));

        // 입력을 뒤집어도 Level마다 atlas의 수와 크기가 순서대로 같다.
        Array<LightmapAtlasRequest> reversed(allocator);
        for (uint32 index = Count; index > 0; --index) {
            REQUIRE(reversed.TryPushBack(LightmapAtlasRequest(requests[index - 1])));
        }

        LightmapAtlasLayout other(allocator);
        REQUIRE(Pack(reversed.View(), other) == ErrorCode::None);
        CHECK(IsValidLayout(reversed.View(), other));
        CHECK(other.atlases.Size() == layout.atlases.Size());
        for (uint32 level = 0; level < LevelCount; ++level) {
            CHECK(HasSameAtlases(layout, other, level));
        }

        // 같은 입력은 같은 결과다.
        REQUIRE(Pack(requests.View(), other) == ErrorCode::None);
        bool isSame = other.atlases.Size() == layout.atlases.Size();
        for (usize index = 0; isSame && index < Count; ++index) {
            isSame = other.placements[index].atlas == layout.placements[index].atlas &&
                     other.placements[index].x == layout.placements[index].x &&
                     other.placements[index].y == layout.placements[index].y;
        }

        CHECK(isSame);
    }
}

TEST(LightmapAtlas_MakesRoomForLargeAllocation) {
    SystemAllocator allocator;
    const LightmapAtlasRequest requests[] = {RequestOf(100, 90), RequestOf(20, 60),
                                             RequestOf(30, 30, 1)};
    LightmapAtlasLayout layout(allocator);
    REQUIRE(Pack(requests, layout) == ErrorCode::None);
    REQUIRE(layout.atlases.Size() == 2);
    // 100 × 92가 들어가는 가장 작은 2 : 1은 256 × 128이다. 남은 자리에 작은 것도 든다.
    CHECK((layout.atlases[0].width == 256 && layout.atlases[0].height == 128));
    CHECK(layout.placements[1].atlas == 0);
    CHECK(layout.atlases[layout.placements[2].atlas].level == 1);
    CHECK(IsValidLayout(requests, layout));
}

// 묶음이 다르면 자리가 남아도 atlas를 나누지 않는다. 묶음 0뿐이면 묶음이 없을 때와 같다.
TEST(LightmapAtlas_KeepsGroupsApart) {
    SystemAllocator allocator;
    constexpr uint32 Count = 60;
    constexpr uint32 GroupCount = 4;
    RandomStream random(5);
    Array<LightmapAtlasRequest> requests(allocator);
    Array<LightmapAtlasRequest> single(allocator);
    for (uint32 index = 0; index < Count; ++index) {
        LightmapAtlasRequest request =
            RequestOf(1 + random.NextUInt32() % 20, 1 + random.NextUInt32() % 20, index % 2);
        REQUIRE(single.TryPushBack(request));
        request.group = random.NextUInt32() % GroupCount;
        REQUIRE(requests.TryPushBack(request));
    }

    LightmapAtlasLayout layout(allocator);
    REQUIRE(Pack(requests.View(), layout) == ErrorCode::None);
    CHECK(IsValidLayout(requests.View(), layout));

    LightmapAtlasLayout alone(allocator);
    REQUIRE(Pack(single.View(), alone) == ErrorCode::None);
    CHECK(alone.atlases.Size() < layout.atlases.Size());
    for (const LightmapAtlasSize& atlas : alone.atlases) {
        CHECK(atlas.group == 0);
    }

    // 묶음 번호 자체는 배치를 바꾸지 않는다.
    for (LightmapAtlasRequest& request : single) {
        request.group = GroupCount;
    }

    LightmapAtlasLayout renumbered(allocator);
    REQUIRE(Pack(single.View(), renumbered) == ErrorCode::None);
    REQUIRE(renumbered.atlases.Size() == alone.atlases.Size());
    for (usize index = 0; index < Count; ++index) {
        CHECK((renumbered.placements[index].atlas == alone.placements[index].atlas &&
               renumbered.placements[index].x == alone.placements[index].x &&
               renumbered.placements[index].y == alone.placements[index].y));
    }
}

TEST(LightmapAtlas_RejectsBadInput) {
    SystemAllocator allocator;
    LightmapAtlasLayout layout(allocator);
    const LightmapAtlasRequest good[] = {RequestOf(8, 8)};
    for (const uint32 maxWidth : {0u, 4u, 100u, 32768u}) {
        CHECK(Pack(good, layout, maxWidth) == ErrorCode::InvalidArgument);
    }

    CHECK(Pack(good, layout, 8) == ErrorCode::None);
    for (const LightmapAtlasRequest& bad :
         {RequestOf(0, 8), RequestOf(8, 0), RequestOf(LightmapAtlasMaxSize + 1, 4),
          RequestOf(4, LightmapAtlasMaxSize / 2 + 1)}) {
        CHECK(Pack(Span<const LightmapAtlasRequest>(&bad, 1), layout) ==
              ErrorCode::InvalidArgument);
    }

    // 하늘 가림이 있는 할당과 없는 할당은 섞이지 않는다. 그림자 채널은 달라도 된다.
    const LightmapAtlasRequest mixed[] = {RequestOf(8, 8),
                                          RequestOf(8, 8, 0, Layers | BakedSkyOcclusionLayer)};
    CHECK(Pack(mixed, layout) == ErrorCode::InvalidArgument);
    const LightmapAtlasRequest shadows[] = {RequestOf(8, 8),
                                            RequestOf(8, 8, 0, Layers | BakedShadowLayer(2))};
    REQUIRE(Pack(shadows, layout) == ErrorCode::None);
    CHECK(layout.atlases[0].layers == (Layers | BakedShadowLayer(2)));

    REQUIRE(Pack({}, layout) == ErrorCode::None);
    CHECK((layout.atlases.IsEmpty() && layout.placements.IsEmpty()));
}

TEST(LightmapAtlas_CoordinatesSkipBorder) {
    const LightmapAtlasSize atlas{128, 64, Layers, 0};
    const LightmapAtlasPlacement placement{0, 32, 16};
    CHECK(LightmapCoordinateScaleBias(34, 18, placement, atlas) ==
          Vec4(32.0f / 128.0f, 16.0f / 64.0f, 33.0f / 128.0f, 17.0f / 64.0f));
    // 한 변이라도 2 이하면 테두리가 없다.
    CHECK(LightmapCoordinateScaleBias(2, 18, placement, atlas) ==
          Vec4(2.0f / 128.0f, 18.0f / 64.0f, 32.0f / 128.0f, 16.0f / 64.0f));
}

TEST(LightmapAtlas_MipChainMatchesTextureSource) {
    const LightmapMipChain wide(8, 4);
    REQUIRE(wide.LevelCount() == 4);
    CHECK((wide.LevelAt(1).width == 4 && wide.LevelAt(1).height == 2 &&
           wide.LevelAt(1).offset == 32));
    CHECK((wide.LevelAt(3).width == 1 && wide.LevelAt(3).height == 1 &&
           wide.LevelAt(3).offset == 42));
    CHECK(wide.TexelCount() == 43);
    const LightmapMipChain largest(LightmapAtlasMaxSize, LightmapAtlasMaxSize);
    CHECK(largest.LevelCount() == LightmapMipChain::MaxLevels);
}

// 덮인 texel만 평균하고 가운데는 올린다.
TEST(LightmapAtlas_AveragesMappedTexels) {
    SystemAllocator allocator;
    ColorImage image(allocator, 4, 4);
    // 왼쪽 위 상자는 셋, 오른쪽 위 상자는 하나가 덮였다. 아래는 비었다.
    image.Set(0, 0, 10);
    image.Set(1, 0, 20);
    image.Set(0, 1, 31);
    image.Set(2, 0, 100);
    REQUIRE(image.Generate(allocator) == ErrorCode::None);
    CHECK(image.At(1, 0, 0) == 20);
    CHECK(image.At(1, 0, 0, 1) == 21);
    CHECK(image.At(1, 0, 0, 3) == 255);
    CHECK(image.At(1, 1, 0) == 100);
    // 다음 단계는 덮음이 큰 쪽(127 × 3 / 4 = 95)에 끌린다. 다른 쪽은 127 / 4 = 31이다.
    CHECK(image.At(2, 0, 0) == (20 * 95 + 100 * 31 + 63) / 126);
    // 덮인 texel은 그대로다.
    CHECK(image.At(0, 0, 1) == 31);

    // 정확히 가운데인 평균은 올린다.
    ColorImage half(allocator, 2, 2);
    half.Set(0, 0, 10);
    half.Set(1, 0, 11);
    REQUIRE(half.Generate(allocator) == ErrorCode::None);
    CHECK(half.At(1, 0, 0) == 11);
}

TEST(LightmapAtlas_FillsEmptyTexels) {
    SystemAllocator allocator;
    ColorImage image(allocator, 16, 16);
    image.Set(0, 0, 40);
    image.Set(1, 0, 40);
    image.Set(0, 1, 40);
    image.Set(1, 1, 80);
    REQUIRE(image.Generate(allocator) == ErrorCode::None);
    // (2, 1)의 왼쪽은 80, 왼쪽 위 대각은 40이다. 대각의 가중치는 1 / 255다.
    CHECK(image.At(0, 2, 1) == 80);
    // (2, 0)의 왼쪽은 40, 왼쪽 아래 대각은 80이다.
    CHECK(image.At(0, 2, 0) == 40);
    // 이웃이 없는 texel은 거친 mip에서 채운다. 비어 있는 texel이 남지 않는다.
    uint32 empty = 0;
    for (uint32 y = 0; y < 16; ++y) {
        for (uint32 x = 0; x < 16; ++x) {
            empty += image.At(0, x, y, 3) == 255 ? 0 : 1;
        }
    }

    CHECK(empty == 0);
    CHECK(image.At(0, 15, 15) == 50);

    // 덮음은 mip마다 넷으로 나뉜다. 한 texel만 덮인 32 × 32에서 mip 4의 덮음은 0이라, 그보다 먼
    // texel은 UE처럼 빈 채로 남는다.
    ColorImage sparse(allocator, 32, 32);
    sparse.Set(0, 0, 40);
    REQUIRE(sparse.Generate(allocator) == ErrorCode::None);
    CHECK((sparse.At(0, 15, 15) == 40 && sparse.At(0, 31, 31) == 0));
    CHECK(sparse.At(0, 31, 31, 3) == 0);

    ColorImage blank(allocator, 8, 4);
    REQUIRE(blank.Generate(allocator) == ErrorCode::None);
    for (const uint8 byte : blank.texels) {
        CHECK(byte == 0);
    }
}

TEST(LightmapAtlas_MipsRejectBadSizes) {
    SystemAllocator allocator;
    ColorImage image(allocator, 4, 4);
    CHECK(GenerateLightmapMips(image.chain, image.texels.View().Slice(0, 4), image.mapped.View(),
                               allocator) == ErrorCode::InvalidArgument);
    CHECK(GenerateLightmapMips(image.chain, image.texels.View(), image.mapped.View().Slice(0, 4),
                               allocator) == ErrorCode::InvalidArgument);
    CHECK(GenerateShadowMips(image.chain, 2, image.texels.View(), image.mapped.View(), allocator) ==
          ErrorCode::InvalidArgument);
    // 덮음은 byte마다라야 한다.
    CHECK(GenerateShadowMips(image.chain, 4, image.texels.View(), image.mapped.View(), allocator) ==
          ErrorCode::InvalidArgument);
}

// 그림자는 byte마다 덮음이 따로이고, 정한 순서로 처음 만난 이웃의 값을 쓴다.
TEST(LightmapAtlas_ShadowChannelsAreSeparate) {
    SystemAllocator allocator;
    const LightmapMipChain chain(4, 4);
    Array<uint8> texels(allocator);
    Array<uint8> mapped(allocator);
    REQUIRE((texels.TryResize(chain.TexelCount() * 4) && mapped.TryResize(16 * 4)));
    const auto set = [&](uint32 x, uint32 y, uint32 channel, uint8 value) noexcept {
        texels[(y * 4 + x) * 4 + channel] = value;
        mapped[(y * 4 + x) * 4 + channel] = 1;
    };
    const auto at = [&](uint32 mip, uint32 x, uint32 y, uint32 channel) noexcept {
        const LightmapMipChain::Level& level = chain.LevelAt(mip);
        return texels[(level.offset + y * level.width + x) * 4 + channel];
    };
    set(1, 1, 0, 10);
    set(2, 1, 0, 21);
    set(1, 0, 2, 200);
    REQUIRE(GenerateShadowMips(chain, 4, texels.View(), mapped.View(), allocator) ==
            ErrorCode::None);
    CHECK(at(0, 0, 1, 0) == 10);
    // (1, 0)은 아래쪽 이웃, (3, 1)은 왼쪽 이웃이다.
    CHECK(at(0, 1, 0, 0) == 10);
    CHECK(at(0, 3, 1, 0) == 21);
    // (0, 0)의 이웃은 오른쪽 아래 대각뿐이다. 채운 texel은 다시 읽지 않는다.
    CHECK(at(0, 0, 0, 0) == 10);
    // 두 칸 떨어진 texel은 비어 있다.
    CHECK(at(0, 0, 3, 0) == 0);
    // 다른 채널은 자기 덮음을 쓴다.
    CHECK(at(0, 1, 1, 2) == 200);
    CHECK(at(0, 1, 1, 1) == 0);
    // mip 1의 두 상자에 하나씩 덮였다. mip 2는 둘의 평균을 올린다.
    CHECK(at(1, 0, 0, 0) == 10);
    CHECK(at(1, 1, 0, 0) == 21);
    CHECK(at(2, 0, 0, 0) == 16);
    CHECK(at(2, 0, 0, 2) == 200);
}

// 이웃을 보는 순서다. 앞 순서의 이웃을 하나씩 비우면 다음 이웃의 값이 나온다.
TEST(LightmapAtlas_ShadowNeighborOrder) {
    struct Neighbor {
        uint32 x;
        uint32 y;
    };
    // 가운데는 (1, 1)이다.
    constexpr Neighbor Order[] = {{2, 1}, {1, 2}, {0, 1}, {1, 0}, {2, 2}, {0, 2}, {0, 0}, {2, 0}};
    constexpr uint32 Count = 8;
    constexpr usize Center = 4 + 1;
    SystemAllocator allocator;
    const LightmapMipChain chain(4, 4);
    for (uint32 removed = 0; removed <= Count; ++removed) {
        Array<uint8> texels(allocator);
        Array<uint8> mapped(allocator);
        REQUIRE((texels.TryResize(chain.TexelCount()) && mapped.TryResize(16)));
        // 덮이지 않은 texel에 있던 값은 쓰지 않는다.
        texels[Center] = 99;
        for (uint32 index = removed; index < Count; ++index) {
            const usize at = usize{Order[index].y} * 4 + Order[index].x;
            texels[at] = static_cast<uint8>(10 * (index + 1));
            mapped[at] = 1;
        }

        REQUIRE(GenerateShadowMips(chain, 1, texels.View(), mapped.View(), allocator) ==
                ErrorCode::None);
        CHECK(texels[Center] == (removed < Count ? 10 * (removed + 1) : 0));
    }
}

// 덮음이 버림으로 0이 된 mip은 평균한 값이 있어도 비운다(UE와 같다).
TEST(LightmapAtlas_ShadowDropsThinCoverage) {
    SystemAllocator allocator;
    const LightmapMipChain chain(16, 16);
    Array<uint8> texels(allocator);
    Array<uint8> mapped(allocator);
    REQUIRE((texels.TryResize(chain.TexelCount()) && mapped.TryResize(256)));
    texels[0] = 200;
    mapped[0] = 1;
    REQUIRE(GenerateShadowMips(chain, 1, texels.View(), mapped.View(), allocator) ==
            ErrorCode::None);
    // 덮음은 255, 63, 15, 3, 0이다.
    CHECK(texels[chain.LevelAt(3).offset] == 200);
    CHECK(texels[chain.LevelAt(4).offset] == 0);
}

// 층마다 정한 텍스처와 byte 자리에 놓인다.
TEST(LightmapAtlas_BuilderPlacesLayers) {
    SystemAllocator allocator;
    constexpr uint32 Size = 4;
    BakedAllocation baked(allocator);
    baked.key.width = Size;
    baked.key.height = Size;
    baked.layers = Layers | BakedSkyOcclusionLayer | BakedShadowLayer(0) | BakedShadowLayer(3);
    REQUIRE((baked.coverage.TryResize(Size * Size) && baked.skyOcclusion.TryResize(64) &&
             baked.shadows[0].TryResize(Size * Size) && baked.shadows[3].TryResize(Size * Size)));
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        REQUIRE(baked.coefficients[index].TryResize(64));
        baked.coefficients[index][5 * 4 + index] = static_cast<uint8>(100 + index);
    }

    // 그림자는 다섯째 texel에서 채널 3만 덮였다. 여섯째 texel은 값이 있지만 덮이지 않았다.
    baked.coverage[5] = static_cast<uint8>(BakedLightmapCoverage | BakedShadowLayer(3));
    baked.skyOcclusion[5 * 4 + 1] = 77;
    baked.shadows[0][5] = 11;
    baked.shadows[3][5] = 33;
    baked.coefficients[0][6 * 4] = 222;

    const LightmapAtlasSize size{16, 8, baked.layers, 0};
    const LightmapAtlasPlacement placement{0, 8, 4};
    // (1, 1)이 놓이는 texel이다.
    constexpr usize Target = 5 * 16 + 9;
    constexpr usize Lower = 16 * 8;
    LightmapAtlasBuilder builder(size, allocator);
    REQUIRE(builder.Prepare() == ErrorCode::None);
    REQUIRE(builder.Add(baked, placement) == ErrorCode::None);
    const LightmapAtlasImages& images = builder.Images();
    CHECK(images.hqCoefficients.Size() == LightmapMipChain(16, 16).TexelCount() * 4);
    CHECK(images.hqCoefficients[Target * 4] == 100);
    CHECK(images.hqCoefficients[(Lower + Target) * 4 + 1] == 101);
    CHECK(images.lqCoefficients[Target * 4 + 2] == 102);
    CHECK(images.lqCoefficients[(Lower + Target) * 4 + 3] == 103);
    CHECK(images.hqCoefficients[(Target + 1) * 4] == 0);
    CHECK(images.skyOcclusion.Size() == LightmapMipChain(16, 8).TexelCount() * 4);
    CHECK(images.skyOcclusion[Target * 4 + 1] == 77);
    // 채널 0은 R(첫 byte), 채널 3은 A다.
    REQUIRE(images.shadowBytesPerTexel == 4);
    CHECK(images.staticShadow[Target * 4] == 0);
    CHECK(images.staticShadow[Target * 4 + 3] == 33);

    // 마치면 mip 1에도 값이 있다.
    REQUIRE(builder.Finish() == ErrorCode::None);
    const usize coarse = 16 * 16 + 2 * 8 + 4;
    CHECK(images.hqCoefficients[coarse * 4] == 100);

    // atlas 밖이거나 없는 층은 받지 않는다.
    LightmapAtlasBuilder other(LightmapAtlasSize{16, 8, Layers, 0}, allocator);
    REQUIRE(other.Prepare() == ErrorCode::None);
    CHECK(other.Add(baked, placement) == ErrorCode::InvalidArgument);
    baked.layers = Layers;
    CHECK(other.Add(baked, LightmapAtlasPlacement{0, 13, 0}) == ErrorCode::InvalidArgument);
    CHECK(other.Add(baked, LightmapAtlasPlacement{0, 0, 5}) == ErrorCode::InvalidArgument);
    CHECK(other.Add(baked, LightmapAtlasPlacement{0, 12, 4}) == ErrorCode::None);
}

// 채널 0만 쓰는 atlas는 texel마다 1 byte다.
TEST(LightmapAtlas_SingleShadowChannelIsGray) {
    SystemAllocator allocator;
    BakedAllocation baked(allocator);
    baked.key.width = 4;
    baked.key.height = 4;
    baked.layers = BakedHighQualityLayer | BakedShadowLayer(0);
    REQUIRE((baked.coverage.TryResize(16) && baked.coefficients[0].TryResize(64) &&
             baked.coefficients[1].TryResize(64) && baked.shadows[0].TryResize(16)));
    baked.coverage[0] = static_cast<uint8>(BakedLightmapCoverage | BakedShadowLayer(0));
    baked.shadows[0][0] = 90;
    LightmapAtlasBuilder builder(LightmapAtlasSize{8, 4, baked.layers, 0}, allocator);
    REQUIRE((builder.Prepare() == ErrorCode::None &&
             builder.Add(baked, LightmapAtlasPlacement{0, 4, 0}) == ErrorCode::None &&
             builder.Finish() == ErrorCode::None));
    const LightmapAtlasImages& images = builder.Images();
    CHECK(images.shadowBytesPerTexel == 1);
    CHECK(images.staticShadow.Size() == LightmapMipChain(8, 4).TexelCount());
    CHECK(images.staticShadow[4] == 90);
    CHECK(images.staticShadow[3] == 90);
    CHECK((images.lqCoefficients.IsEmpty() && images.skyOcclusion.IsEmpty()));
}

} // namespace rocks::ignis::test::lightmap_atlas_tests_file
