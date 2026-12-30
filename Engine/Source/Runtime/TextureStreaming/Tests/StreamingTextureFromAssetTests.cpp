#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <TextureStreaming/ResidencyPlanner.h>
#include <TextureStreaming/StreamingTextureFromAsset.h>

using namespace rocks;
// 에셋을 상주 계획의 값으로 바꾸는 시험이다(Docs/Design/TextureStreaming 4.3·4.4·4.10절).
namespace texture_streaming_asset_tests_file {

using namespace rocks::streaming;

namespace {

struct TextureTypes {
    explicit TextureTypes(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterTextureTypes(registration));
    }

    ~TextureTypes() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

// 1024×1024, mip 11개, 상주 꼬리 7, texel마다 1 byte인 텍스처로 채운다.
void FillTexture(Texture& texture) noexcept {
    TexturePlatformData& data = texture.platformData;
    data.dimension = TextureDimension::Texture2D;
    data.sizeX = 1024;
    data.sizeY = 1024;
    data.sizeZ = 1;
    data.numMips = 11;
    data.numSlices = 1;
    data.residentTailMips = 7;
    data.mips.Clear();
    for (uint32 index = 0; index < data.numMips; ++index) {
        auto mip = data.mips.TryEmplaceBack();
        REQUIRE(mip);
        const uint32 side = 1024u >> index;
        mip.Value()->sizeX = side;
        mip.Value()->sizeY = side;
        mip.Value()->sizeZ = 1;
        mip.Value()->byteSize = uint64{side} * side;
    }
}

// 채운 Texture2D 하나를 만들어 body에 넘긴다.
template <class Body>
void WithTexture(Body&& body) noexcept {
    SystemAllocator allocator;
    TextureTypes fixture(allocator);
    ObjectRegistry objects(allocator, fixture.types, {0x7453, 1});
    {
        auto created = objects.NewObject<Texture2D>(objects.OwnerAccess(), TypeIdOf<Texture2D>());
        REQUIRE(created);
        {
            auto borrowed =
                objects.Resolve<Texture2D>(objects.OwnerAccess(), created.Value().Handle());
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            FillTexture(*value.Value());
            body(static_cast<Texture&>(*value.Value()));
        }

        created.Value().Reset();
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
}

} // namespace

TEST(TextureStreaming_AssetConditions) {
    WithTexture([](Texture& texture) noexcept {
        TexturePlatformData& data = texture.platformData;
        CHECK(IsStreamingTexture(texture));
        // 바꾼 값 하나가 스트리밍을 끄는지 보고 되돌린다.
        const auto stops = [&texture](auto& field, auto value) noexcept {
            const auto saved = field;
            field = value;
            const bool streaming = IsStreamingTexture(texture);
            const auto made = MakeStreamingTextureDesc(texture);
            field = saved;
            return !streaming && !made && made.Error() == ErrorCode::InvalidArgument;
        };
        CHECK(stops(texture.lodGroup, TextureGroup::UI));
        CHECK(stops(texture.availability, TextureAvailability::CPU));
        CHECK(stops(texture.mipLoadOptions, TextureMipLoadOptions::OnlyFirstMip));
        CHECK(!stops(texture.mipLoadOptions, TextureMipLoadOptions::AllMips));
        CHECK(stops(data.numMips, 1u));
        CHECK(stops(data.numMips, 0u));
        CHECK(stops(data.residentTailMips, 11u));
        CHECK(stops(data.dimension, TextureDimension::TextureCube));
        CHECK(stops(data.dimension, TextureDimension::TextureCubeArray));
        CHECK(!stops(data.dimension, TextureDimension::Texture2DArray));
        CHECK(stops(data.sizeX, 1000u));
        CHECK(stops(data.sizeY, 1000u));
        // 정사각형이 아니어도 2의 거듭제곱이면 된다.
        CHECK(!stops(data.sizeY, 256u));
        // 깊이는 볼륨만 본다.
        CHECK(!stops(data.sizeZ, 3u));
        data.dimension = TextureDimension::Volume;
        CHECK(IsStreamingTexture(texture));
        CHECK(stops(data.sizeZ, 3u));
        data.dimension = TextureDimension::Texture2D;

        texture.neverStream = 1;
        CHECK(!IsStreamingTexture(texture));
        texture.neverStream = 0;
        texture.virtualTextureStreaming = 1;
        CHECK(!IsStreamingTexture(texture));
        texture.virtualTextureStreaming = 0;
        CHECK(IsStreamingTexture(texture));
    });
}

TEST(TextureStreaming_AssetValues) {
    WithTexture([](Texture& texture) noexcept {
        texture.numCinematicMipLevels = 2;
        texture.platformData.streaming.numStreamedMips = 3;
        texture.platformData.streaming.numOptionalMips = 1;
        texture.platformData.streaming.highPriorityLoad = true;
        StreamingTextureOptions options;
        options.revision = 9;
        options.optionalMipsAvailable = true;
        options.useCinematicMips = true;
        options.assetScale = 0.5f;
        auto made = MakeStreamingTextureDesc(texture, options);
        REQUIRE(made);
        const StreamingTextureDesc& desc = made.Value();
        CHECK(desc.revision == 9 && desc.mipCount == 11 && desc.residentTailMips == 7);
        CHECK(desc.optionalMips == 1 && desc.optionalMipsAvailable);
        CHECK(desc.streamedMips == 3);
        CHECK(desc.mipBias == 0 && desc.groupMaxMips == 0 && desc.globalMipBias == 0);
        CHECK(desc.cinematicMips == 2 && desc.useCinematicMips);
        CHECK(desc.assetScale == 0.5f && desc.highPriority);
        CHECK(!desc.forceResident && !desc.terrain && !desc.hierarchicalLod && !desc.lightmap);
        // 작은 mip부터 더한 값이다.
        CHECK(desc.mipBytes[0] == 1 && desc.mipBytes[1] == 5 && desc.mipBytes[2] == 21);
        CHECK(desc.mipBytes[10] == ((uint64{1} << 22) - 1) / 3);

        texture.numCinematicMipLevels = -4;
        texture.globalForceMipLevelsToBeResident = 1;
        made = MakeStreamingTextureDesc(texture);
        REQUIRE(made);
        CHECK(made.Value().cinematicMips == 0 && made.Value().forceResident);
        CHECK(!made.Value().optionalMipsAvailable);
    });
}

// 메타의 0 이하는 값이 없는 것이다. 메모리 등급 bias에서 쿠킹이 이미 뺀 몫을 덜어 낸다.
TEST(TextureStreaming_AssetGroupLimits) {
    TextureStreamingMeta meta;
    CHECK(MakeTextureGroupLimits(meta) == TextureGroupLimits{});
    meta.maxLodSizeLow = 128;
    meta.maxLodSizeMedium = 256;
    meta.maxLodSizeHigh = 512;
    meta.maxLodSizeEpic = 1024;
    meta.lodBias = 1;
    meta.lodBiasSmaller = 3;
    meta.maxLodSizeSmaller = 300;
    TextureGroupLimits expected{.qualitySizes = {128, 256, 512, 1024},
                                .smallerSize = 300,
                                .smallestSize = 300,
                                .smallerBias = 2,
                                .smallestBias = 2};
    CHECK(MakeTextureGroupLimits(meta) == expected);
    meta.lodBiasSmallest = 4;
    meta.maxLodSizeSmallest = 100;
    expected.smallestSize = 100;
    expected.smallestBias = 3;
    CHECK(MakeTextureGroupLimits(meta) == expected);
    // 쿠킹이 더 많이 뺐으면 더 뺄 것이 없다. 음수 bias는 뺀 것이 아니다.
    meta.lodBias = 5;
    CHECK(MakeTextureGroupLimits(meta).smallestBias == 0);
    meta.lodBias = -2;
    CHECK(MakeTextureGroupLimits(meta).smallerBias == 3);
}

// 스트리밍하지 않는 텍스처는 메모리 등급과 품질 등급의 상한만큼 위쪽 mip을 건너뛴다.
TEST(TextureStreaming_TopMipsToSkip) {
    WithTexture([](Texture& texture) noexcept {
        TexturePlatformData& data = texture.platformData;
        data.pixelFormat =
            static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::RGBA8Unorm));
        data.streaming.maxLodSizeLow = 256;
        data.streaming.maxLodSizeSmaller = 128;
        CHECK(TopMipsToSkip(texture, {}) == 0);
        CHECK(TopMipsToSkip(texture, {.quality = 0}) == 0);
        CHECK(TopMipsToSkip(texture, {.maxQuality = 0}) == 2);
        CHECK(TopMipsToSkip(texture, {.quality = 0, .maxQuality = 3}) == 0);
        CHECK(TopMipsToSkip(texture, {.maxQuality = 0, .memoryTier = 1}) == 3);
        // 가장 작은 mip은 남긴다.
        data.streaming.lodBiasSmaller = 100;
        CHECK(TopMipsToSkip(texture, {.memoryTier = 1}) == data.numMips - 1);
        texture.lodGroup = TextureGroup::UI;
        CHECK(TopMipsToSkip(texture, {.memoryTier = 1}) == 0);
        texture.lodGroup = TextureGroup::World;

        // BC 텍스처는 가장 큰 mip이 4의 배수인 데까지만이다.
        data.pixelFormat =
            static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::BC1Unorm));
        CHECK(TopMipsToSkip(texture, {.memoryTier = 1}) == data.numMips - 3);
        data.mips[1].sizeX = 510;
        data.mips[2].sizeX = 255;
        CHECK(TopMipsToSkip(texture, {.maxQuality = 0}) == 0);

        CHECK(data.mips.TryPopBack());
        CHECK(TopMipsToSkip(texture, {.memoryTier = 1}) == 0);
    });
}

TEST(TextureStreaming_NonSquareAssetIdealMips) {
    // mip 수는 긴 변으로 센다: 2048×256의 mip은 12개이고, 512 texel이 필요하면 10개다.
    WithTexture([](Texture& texture) noexcept {
        TexturePlatformData& data = texture.platformData;
        data.sizeX = 2048;
        data.sizeY = 256;
        data.numMips = 12;
        REQUIRE(data.mips.TryEmplaceBack());
        for (uint32 index = 0; index < data.numMips; ++index) {
            const uint32 width = 2048u >> index;
            const uint32 height = 256u >> index > 0 ? 256u >> index : 1u;
            data.mips[index].sizeX = width;
            data.mips[index].sizeY = height;
            data.mips[index].sizeZ = 1;
            data.mips[index].byteSize = uint64{width} * height;
        }

        StreamingTextureOptions options;
        options.assetScale = 1.0f;
        auto desc = MakeStreamingTextureDesc(texture, options);
        REQUIRE(desc);
        CHECK(desc.Value().mipCount == 12);
        CHECK(desc.Value().BytesFor(12) - desc.Value().BytesFor(11) == 2048 * 256);
        CHECK(desc.Value().BytesFor(1) == 1 && desc.Value().BytesFor(4) == 15);

        SystemAllocator allocator;
        ResidencyPlanner planner(allocator);
        auto added = planner.AddTexture(desc.Value(), desc.Value().residentTailMips);
        REQUIRE(added);
        TextureUseDesc use;
        use.kind = StreamingUseKind::FixedSize;
        use.texelFactor = 512.0f;
        auto recorded = planner.AddUse(added.Value(), use);
        REQUIRE(recorded);
        const auto ideal = [&](float texels) noexcept {
            use.texelFactor = texels;
            CHECK(planner.UpdateUse(recorded.Value(), use));
            CHECK(planner.Begin(ResidencyInput{}));
            while (planner.IsRunning()) {
                CHECK(planner.Advance());
            }

            auto found = planner.FindResidency(added.Value());
            CHECK(found);
            return found.Value().idealMips;
        };
        CHECK(ideal(512.0f) == 10);
        CHECK(ideal(513.0f) == 11);
        CHECK(ideal(2048.0f) == 12);
        // 짧은 변이 이미 1 texel인 작은 mip은 상주 꼬리다.
        CHECK(ideal(4.0f) == 7);
    });
}

TEST(TextureStreaming_AssetGroups) {
    WithTexture([](Texture& texture) noexcept {
        const auto make = [&texture](TextureGroup group, float scale) noexcept {
            texture.lodGroup = group;
            StreamingTextureOptions options;
            options.assetScale = scale;
            auto made = MakeStreamingTextureDesc(texture, options);
            CHECK(made);
            return made ? made.Value() : StreamingTextureDesc{};
        };
        CHECK(make(TextureGroup::World, 1.0f).assetScale == 1.0f);
        CHECK(make(TextureGroup::Skybox, 1.0f).forceResident);
        CHECK(make(TextureGroup::HierarchicalLOD, 1.0f).hierarchicalLod);
        for (const TextureGroup group :
             {TextureGroup::Terrain_Heightmap, TextureGroup::Terrain_Weightmap}) {
            CHECK(make(group, 0.1f).terrain);
            CHECK(make(group, 0.1f).assetScale == DefaultStreamingAssetScale);
        }

        for (const TextureGroup group : {TextureGroup::Lightmap, TextureGroup::Shadowmap}) {
            CHECK(make(group, 1.0f).lightmap);
            CHECK(make(group, 1.0f).assetScale == 0.2f);
            CHECK(make(group, 0.1f).assetScale == 0.1f);
        }
    });
}

TEST(TextureStreaming_AssetErrors) {
    WithTexture([](Texture& texture) noexcept {
        TexturePlatformData& data = texture.platformData;
        const auto error = [&texture](const StreamingTextureOptions& options = {}) noexcept {
            const auto made = MakeStreamingTextureDesc(texture, options);
            return made ? ErrorCode::None : made.Error();
        };
        CHECK(error() == ErrorCode::None);
        data.streaming.numOptionalMips = 4;
        CHECK(error() == ErrorCode::None);
        data.streaming.numOptionalMips = 5;
        CHECK(error() == ErrorCode::CorruptData);
        data.streaming.numOptionalMips = 0;
        data.residentTailMips = 0;
        CHECK(error() == ErrorCode::CorruptData);
        data.residentTailMips = 7;
        data.mips[3].byteSize = 0;
        CHECK(error() == ErrorCode::CorruptData);
        data.mips[3].byteSize = NumericLimits<uint64>::Max();
        CHECK(error() == ErrorCode::CorruptData);
        data.mips[3].byteSize = 128 * 128;
        data.numMips = 10;
        CHECK(error() == ErrorCode::CorruptData);
        data.numMips = MaxStreamingMips + 1;
        CHECK(error() == ErrorCode::Unsupported);
        data.numMips = 11;
        StreamingTextureOptions options;
        options.assetScale = 0.0f;
        CHECK(error(options) == ErrorCode::InvalidArgument);
    });
}

} // namespace texture_streaming_asset_tests_file
