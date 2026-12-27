// 스트리밍 셀 조명 몫의 byte 형식 시험(Docs/Design/Ignis 14.17.5절): 모든 칸의 왕복, 같은 입력 같은
// byte, bulk 번호 풀기, 규칙 위반 쓰기 거부, 잘림(모든 길이)·남은 byte·다른 판·범위 밖 bulk·규칙
// 위반 읽기 거부, 벽돌 층을 bulk 하나에 이은 셀 볼륨(14.17.7절).
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>
#include <TestSupport/Test.h>

namespace rocks::test::lighting_part_tests_file {

namespace {

constexpr LightBakeKey FirstKey{1, 1};
constexpr LightBakeKey SecondKey{1, 2};
constexpr LightBakeKey LightKey{2, 1};
constexpr LightBakeKey SunKey{2, 2};
constexpr Guid InstanceGuid{0x77, 0x88};

// 머리에서 판이 있는 자리다(마법수 u32 뒤).
constexpr usize VersionOffset = 4;

constexpr uint32 DepthSizeX = 3;
constexpr uint32 DepthSizeY = 2;
constexpr uint64 DepthBytes = DepthSizeX * DepthSizeY * 2;
constexpr uint64 IndirectionTexels = 8;
constexpr uint64 BrickTexels = 64;

AssetId Texture(uint64 low) noexcept {
    return AssetId{Guid{0x7e, low}};
}

BulkDataRef Bulk(uint32 id, uint64 bytes) noexcept {
    BulkDataRef ref;
    ref.bulkId = id;
    ref.rawBytes = bytes;
    ref.hash.bytes[0] = static_cast<uint8>(id);
    return ref;
}

// 시험 몫과 그 몫이 쓰는 레벨 패키지의 bulk 표다.
struct PartFixture {
    explicit PartFixture(Allocator& allocator) noexcept : part(allocator), bulk(allocator) {
    }

    LightingPart part;
    Array<BulkDataRef> bulk;
};

LightmapInstanceEntry Instance(Allocator& allocator, const LightBakeKey& key, uint32 lod,
                               int32 atlas) {
    LightmapInstanceEntry entry(allocator);
    entry.key = key;
    entry.lod = lod;
    entry.atlas = atlas;
    entry.lightmapCoordinateScaleBias = Vec4(0.25f, 0.5f, 0.125f, 0.0625f);
    entry.shadowmapCoordinateScaleBias = Vec4(0.5f, 0.25f, 0.0f, 0.75f);
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        const float base = static_cast<float>(index);
        entry.scaleVectors[index] = Vec4(base, base + 0.25f, base + 0.5f, base + 0.75f);
        entry.addVectors[index] = Vec4(-base, -base - 0.25f, -base - 0.5f, -base - 0.75f);
    }

    entry.shadowChannelMask = atlas == NoLightmapAtlas ? uint8{0} : uint8{5};
    entry.invUniformPenumbraSize = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    return entry;
}

VolumeLightmapLayer Layer(graphics::PixelFormat format, const BulkDataRef& data) noexcept {
    VolumeLightmapLayer layer;
    layer.pixelFormat = static_cast<uint8>(format);
    layer.data = data;
    return layer;
}

// 모든 칸이 기본값과 다른 몫이다.
void Fill(PartFixture& fixture) {
    Allocator& allocator = fixture.bulk.GetAllocator();
    LightingPart& part = fixture.part;
    LightingAtlasTextures first;
    first.hqCoefficients = Texture(1);
    first.lqCoefficients = Texture(2);
    LightingAtlasTextures second;
    second.skyOcclusion = Texture(3);
    second.staticShadow = Texture(4);
    REQUIRE(part.atlases.TryPushBack(first).IsOk());
    REQUIRE(part.atlases.TryPushBack(second).IsOk());

    LightmapInstanceEntry entry = Instance(allocator, FirstKey, 0, 1);
    REQUIRE(entry.irrelevantLights.TryPushBack(SunKey).IsOk());
    REQUIRE(entry.irrelevantLights.TryPushBack(LightKey).IsOk());
    REQUIRE(part.instances.TryPushBack(Move(entry)).IsOk());
    REQUIRE(part.instances.TryPushBack(Instance(allocator, FirstKey, 2, 0)).IsOk());
    REQUIRE(part.instances.TryPushBack(Instance(allocator, SecondKey, 0, NoLightmapAtlas)).IsOk());

    LightBakeLightEntry light;
    light.key = LightKey;
    light.shadowMapChannel = 3;
    light.depthMap.worldToLight.m[12] = -1234567.875;
    light.depthMap.sizeX = DepthSizeX;
    light.depthMap.sizeY = DepthSizeY;
    light.depthMap.depthSamples = Bulk(70, DepthBytes);
    REQUIRE(part.lights.TryPushBack(light).IsOk());
    LightBakeLightEntry sun;
    sun.key = SunKey;
    sun.hasStaticLighting = true;
    REQUIRE(part.lights.TryPushBack(sun).IsOk());

    VolumeLightmapEntry volume(allocator);
    volume.levelInstance = InstanceGuid;
    VolumeLightmapData& data = volume.data;
    data.bounds = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(4.0, 5.0, 6.0));
    data.indirectionDimensions = IntVec3(2, 2, 2);
    data.indirection = Layer(graphics::PixelFormat::RGBA8Uint, Bulk(50, IndirectionTexels * 4));
    data.brickSize = 3;
    data.brickDataDimensions = IntVec3(4, 4, 4);
    data.ambientVector = Layer(graphics::PixelFormat::RG11B10Ufloat, Bulk(51, BrickTexels * 4));
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        data.shCoefficients[index] =
            Layer(graphics::PixelFormat::BGRA8Unorm, Bulk(60 + index, BrickTexels * 4));
    }

    data.directionalLightShadowing = Layer(graphics::PixelFormat::R8Unorm, Bulk(52, BrickTexels));
    REQUIRE(data.subLevelBrickPositions.TryPushBack(IntVec3(1, -2, 3)).IsOk());
    REQUIRE(data.indirectionOriginalValues.TryPushBack(0xdeadbeefu).IsOk());
    REQUIRE(part.volumes.TryPushBack(Move(volume)).IsOk());

    // 몫이 쓰지 않는 ref도 표에 있을 수 있다(다른 항목의 것). 번호는 자리로 정해진다.
    REQUIRE(fixture.bulk.TryPushBack(Bulk(99, 1)).IsOk());
    REQUIRE(fixture.bulk.TryPushBack(Bulk(70, DepthBytes)).IsOk());
    REQUIRE(fixture.bulk.TryPushBack(Bulk(50, IndirectionTexels * 4)).IsOk());
    REQUIRE(fixture.bulk.TryPushBack(Bulk(51, BrickTexels * 4)).IsOk());
    REQUIRE(fixture.bulk.TryPushBack(Bulk(52, BrickTexels)).IsOk());
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        REQUIRE(fixture.bulk.TryPushBack(Bulk(60 + index, BrickTexels * 4)).IsOk());
    }
}

constexpr uint64 PackedBytes = BrickTexels * (4 + 4 * VolumeLightmapShLayerCount + 1);

// 벽돌 하나의 층을 bulk 하나에 이은 셀 몫이다. 하늘 층은 없다.
void FillPacked(PartFixture& fixture) {
    VolumeLightmapEntry volume(fixture.bulk.GetAllocator());
    VolumeLightmapData& data = volume.data;
    data.bounds = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(4.0, 5.0, 6.0));
    data.indirectionDimensions = IntVec3(2, 2, 2);
    data.brickSize = 3;
    data.brickDataDimensions = IntVec3(4, 4, 4);
    data.ambientVector = Layer(graphics::PixelFormat::RG11B10Ufloat, BulkDataRef{});
    for (VolumeLightmapLayer& layer : data.shCoefficients) {
        layer = Layer(graphics::PixelFormat::BGRA8Unorm, BulkDataRef{});
    }

    data.directionalLightShadowing = Layer(graphics::PixelFormat::R8Unorm, BulkDataRef{});
    for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
        VolumeLightmapLayer& layer = PackedVolumeLayer(data, index);
        if (&layer != &data.skyBentNormal) {
            layer.data.bulkId = 80;
            layer.data.rawBytes =
                &layer == &data.directionalLightShadowing ? BrickTexels : BrickTexels * 4;
        }
    }

    REQUIRE(data.subLevelBrickPositions.TryPushBack(IntVec3(1, 0, 1)).IsOk());
    fixture.part.packedVolume = Bulk(80, PackedBytes);
    REQUIRE(fixture.part.volumes.TryPushBack(Move(volume)).IsOk());
    REQUIRE(fixture.bulk.TryPushBack(Bulk(80, PackedBytes)).IsOk());
}

// 패키지 쓰기가 bulkId를 다시 매긴 표다(내용은 같다).
void Renumber(Array<BulkDataRef>& bulk) noexcept {
    for (usize index = 0; index < bulk.Size(); ++index) {
        bulk[index].bulkId = static_cast<uint32>(index + 1);
    }
}

ErrorCode ReadError(Allocator& allocator, Span<const uint8> bytes, Span<const BulkDataRef> bulk) {
    LightingPart out(allocator);
    CHECK(out.atlases.TryPushBack(LightingAtlasTextures()).IsOk());
    auto read = ReadLightingPart(bytes, bulk, out);
    if (read) {
        return ErrorCode::None;
    }

    // 실패하면 앞의 내용도 남지 않는다.
    CHECK(out.IsEmpty());
    return read.Error();
}

} // namespace

TEST(LightingPart_RoundTripKeepsEveryField) {
    SystemAllocator allocator;
    PartFixture fixture(allocator);
    Fill(fixture);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).IsOk());

    Array<uint8> again(allocator);
    REQUIRE(WriteLightingPart(fixture.part, fixture.bulk.View(), again).IsOk());
    CHECK(bytes == again);

    Renumber(fixture.bulk);
    LightingPart out(allocator);
    REQUIRE(ReadLightingPart(bytes.View(), fixture.bulk.View(), out).IsOk());

    REQUIRE(out.atlases.Size() == 2);
    CHECK(out.atlases[0].hqCoefficients == Texture(1));
    CHECK(out.atlases[0].lqCoefficients == Texture(2));
    CHECK(out.atlases[0].skyOcclusion.IsNull());
    CHECK(out.atlases[0].staticShadow.IsNull());
    CHECK(out.atlases[1].hqCoefficients.IsNull());
    CHECK(out.atlases[1].skyOcclusion == Texture(3));
    CHECK(out.atlases[1].staticShadow == Texture(4));

    REQUIRE(out.instances.Size() == 3);
    for (usize index = 0; index < out.instances.Size(); ++index) {
        const LightmapInstanceEntry& expected = fixture.part.instances[index];
        const LightmapInstanceEntry& actual = out.instances[index];
        CHECK(actual.key == expected.key);
        CHECK(actual.lod == expected.lod);
        CHECK(actual.atlas == expected.atlas);
        CHECK(actual.lightmapCoordinateScaleBias == expected.lightmapCoordinateScaleBias);
        CHECK(actual.shadowmapCoordinateScaleBias == expected.shadowmapCoordinateScaleBias);
        for (uint32 at = 0; at < LightmapCoefficientCount; ++at) {
            CHECK(actual.scaleVectors[at] == expected.scaleVectors[at]);
            CHECK(actual.addVectors[at] == expected.addVectors[at]);
        }

        CHECK(actual.shadowChannelMask == expected.shadowChannelMask);
        CHECK(actual.invUniformPenumbraSize == expected.invUniformPenumbraSize);
        CHECK(actual.irrelevantLights == expected.irrelevantLights);
    }

    const LightmapInstanceEntry* found = FindLightmapInstance(out.instances.View(), FirstKey, 2);
    REQUIRE(found != nullptr);
    CHECK(found->atlas == 0);

    REQUIRE(out.lights.Size() == 2);
    const LightBakeLightEntry& light = out.lights[0];
    CHECK(light.key == LightKey);
    CHECK(light.shadowMapChannel == 3);
    CHECK(!light.hasStaticLighting);
    CHECK(light.depthMap.worldToLight.m[12] == -1234567.875);
    CHECK(light.depthMap.sizeX == DepthSizeX);
    CHECK(light.depthMap.sizeY == DepthSizeY);
    CHECK(light.depthMap.depthSamples == fixture.bulk[1]);
    CHECK(out.lights[1].hasStaticLighting);
    CHECK(out.lights[1].shadowMapChannel == NoShadowMapChannel);
    CHECK(out.lights[1].depthMap.IsEmpty());

    REQUIRE(out.volumes.Size() == 1);
    CHECK(out.volumes[0].levelInstance == InstanceGuid);
    const VolumeLightmapData& data = out.volumes[0].data;
    CHECK(data.bounds.min == Vec3d(-1.0, -2.0, -3.0));
    CHECK(data.bounds.max == Vec3d(4.0, 5.0, 6.0));
    CHECK(data.indirectionDimensions == IntVec3(2, 2, 2));
    CHECK(data.indirection.Format() == graphics::PixelFormat::RGBA8Uint);
    CHECK(data.indirection.data == fixture.bulk[2]);
    CHECK(data.brickSize == 3);
    CHECK(data.brickDataDimensions == IntVec3(4, 4, 4));
    CHECK(data.ambientVector.data == fixture.bulk[3]);
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        CHECK(data.shCoefficients[index].Format() == graphics::PixelFormat::BGRA8Unorm);
        CHECK(data.shCoefficients[index].data == fixture.bulk[5 + index]);
    }

    CHECK(data.skyBentNormal.IsEmpty());
    CHECK(data.directionalLightShadowing.data == fixture.bulk[4]);
    REQUIRE(data.subLevelBrickPositions.Size() == 1);
    CHECK(data.subLevelBrickPositions[0] == IntVec3(1, -2, 3));
    REQUIRE(data.indirectionOriginalValues.Size() == 1);
    CHECK(data.indirectionOriginalValues[0] == 0xdeadbeefu);
}

TEST(LightingPart_CellPartNeedsNoBulk) {
    SystemAllocator allocator;
    LightingPart part(allocator);
    REQUIRE(part.atlases.TryPushBack(LightingAtlasTextures()).IsOk());
    REQUIRE(part.instances.TryPushBack(Instance(allocator, FirstKey, 0, 0)).IsOk());
    Array<uint8> bytes(allocator);
    REQUIRE(WriteLightingPart(part, {}, bytes).IsOk());
    LightingPart out(allocator);
    REQUIRE(ReadLightingPart(bytes.View(), {}, out).IsOk());
    CHECK(out.instances.Size() == 1);
    CHECK(!out.IsEmpty());
}

TEST(LightingPart_WriteRefusesBrokenTables) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryPushBack(uint8{1}).IsOk());

    // 순서가 어긋난 표다.
    LightingPart unsorted(allocator);
    REQUIRE(
        unsorted.instances.TryPushBack(Instance(allocator, SecondKey, 0, NoLightmapAtlas)).IsOk());
    REQUIRE(
        unsorted.instances.TryPushBack(Instance(allocator, FirstKey, 0, NoLightmapAtlas)).IsOk());
    CHECK(WriteLightingPart(unsorted, {}, bytes).Error() == ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());

    // 없는 atlas 번호다.
    LightingPart outside(allocator);
    REQUIRE(outside.instances.TryPushBack(Instance(allocator, FirstKey, 0, 0)).IsOk());
    CHECK(WriteLightingPart(outside, {}, bytes).Error() == ErrorCode::InvalidArgument);

    // 레벨 패키지의 표에 없는 bulk다.
    PartFixture fixture(allocator);
    Fill(fixture);
    REQUIRE(fixture.bulk.TryRemoveAt(1, 1).IsOk());
    CHECK(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());
}

TEST(LightingPart_ReadRefusesDamage) {
    SystemAllocator allocator;
    PartFixture fixture(allocator);
    Fill(fixture);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).IsOk());
    const Span<const BulkDataRef> bulk = fixture.bulk.View();
    REQUIRE(ReadError(allocator, bytes.View(), bulk) == ErrorCode::None);

    // 어디서 잘려도 손상이다.
    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadError(allocator, bytes.View().Left(size), bulk) == ErrorCode::CorruptData);
    }

    // bulk 표가 모자라거나 크기가 다르다.
    CHECK(ReadError(allocator, bytes.View(), bulk.Left(bulk.Size() - 1)) == ErrorCode::CorruptData);
    fixture.bulk[1].rawBytes += 2;
    CHECK(ReadError(allocator, bytes.View(), fixture.bulk.View()) == ErrorCode::CorruptData);
    fixture.bulk[1].rawBytes -= 2;

    // 남은 byte와 다른 마법수·판이다.
    REQUIRE(bytes.TryPushBack(uint8{0}).IsOk());
    CHECK(ReadError(allocator, bytes.View(), fixture.bulk.View()) == ErrorCode::CorruptData);
    (void)bytes.TryPopBack();
    bytes[VersionOffset] = static_cast<uint8>(LightingPartFormatVersion + 1);
    CHECK(ReadError(allocator, bytes.View(), fixture.bulk.View()) == ErrorCode::Unsupported);
    bytes[VersionOffset] = static_cast<uint8>(LightingPartFormatVersion);
    bytes[0] ^= uint8{1};
    CHECK(ReadError(allocator, bytes.View(), fixture.bulk.View()) == ErrorCode::CorruptData);
    bytes[0] ^= uint8{1};
}

TEST(LightingPart_PackedVolumeKeepsLayers) {
    SystemAllocator allocator;
    PartFixture fixture(allocator);
    FillPacked(fixture);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).IsOk());
    Renumber(fixture.bulk);
    LightingPart out(allocator);
    REQUIRE(ReadLightingPart(bytes.View(), fixture.bulk.View(), out).IsOk());
    CHECK(out.packedVolume == fixture.bulk[0]);
    REQUIRE(out.volumes.Size() == 1);
    const VolumeLightmapData& data = out.volumes[0].data;
    const VolumeLightmapData& expected = fixture.part.volumes[0].data;
    CHECK(data.indirection.IsEmpty());
    CHECK(data.subLevelBrickPositions == expected.subLevelBrickPositions);
    for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
        const VolumeLightmapLayer& layer = PackedVolumeLayer(data, index);
        const VolumeLightmapLayer& source = PackedVolumeLayer(expected, index);
        CHECK(layer.pixelFormat == source.pixelFormat);
        CHECK(layer.IsEmpty() == (&layer == &data.skyBentNormal));
        CHECK(layer.data.rawBytes == source.data.rawBytes);
        // 층의 ref는 이은 bulk의 번호만 가진다.
        CHECK(layer.data.bulkId == (layer.IsEmpty() ? 0u : fixture.bulk[0].bulkId));
        CHECK(layer.data.hash == ContentHash{});
    }

    // 어디서 잘려도, 이은 bulk가 없거나 크기가 달라도 손상이다.
    const Span<const BulkDataRef> bulk = fixture.bulk.View();
    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadError(allocator, bytes.View().Left(size), bulk) == ErrorCode::CorruptData);
    }

    CHECK(ReadError(allocator, bytes.View(), {}) == ErrorCode::CorruptData);
    for (const uint64 size : {PackedBytes - 1, PackedBytes + 1}) {
        fixture.bulk[0].rawBytes = size;
        CHECK(ReadError(allocator, bytes.View(), bulk) == ErrorCode::CorruptData);
    }
}

TEST(LightingPart_PackedVolumeRefusesOtherShapes) {
    enum class Break : uint8 {
        None,
        NotInTable,
        Indirection,
        SecondVolume,
        OtherBulk,
        ExtraBytes,
        MissingBytes
    };
    for (const Break damage :
         {Break::None, Break::NotInTable, Break::Indirection, Break::SecondVolume, Break::OtherBulk,
          Break::ExtraBytes, Break::MissingBytes}) {
        SystemAllocator allocator;
        PartFixture fixture(allocator);
        FillPacked(fixture);
        VolumeLightmapData& data = fixture.part.volumes[0].data;
        switch (damage) {
        case Break::None:
            break;
        case Break::NotInTable:
            fixture.bulk.Clear();
            break;
        case Break::Indirection:
            data.indirection =
                Layer(graphics::PixelFormat::RGBA8Uint, Bulk(80, IndirectionTexels * 4));
            break;
        case Break::SecondVolume: {
            VolumeLightmapEntry second(allocator);
            second.levelInstance = InstanceGuid;
            REQUIRE(fixture.part.volumes.TryPushBack(Move(second)).IsOk());
            break;
        }
        case Break::OtherBulk:
            data.ambientVector.data.bulkId = 81;
            break;
        case Break::ExtraBytes:
        case Break::MissingBytes: {
            // 층은 모두 맞고 이은 byte의 수만 한 층만큼 남거나 모자란다.
            const uint64 bytes =
                damage == Break::ExtraBytes ? PackedBytes + BrickTexels : PackedBytes - BrickTexels;
            fixture.part.packedVolume.rawBytes = bytes;
            fixture.bulk[0].rawBytes = bytes;
            break;
        }
        }

        Array<uint8> bytes(allocator);
        CHECK(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).Error() ==
              (damage == Break::None ? ErrorCode::None : ErrorCode::InvalidArgument));
    }
}

// 읽을 때도 표 규칙을 규칙마다 본다. 형식은 맞고 값만 어긋난 byte다.
TEST(LightingPart_ReadChecksEveryRule) {
    // 구역의 자리다(LightingPart.cpp의 쓰기 순서).
    constexpr usize HeaderBytes = 12;
    constexpr usize CountBytes = 4;
    constexpr usize KeyBytes = 16;
    constexpr usize AtlasTableBytes = 2 * 64;
    constexpr usize VectorBytes = 16;
    constexpr usize FirstInstance = HeaderBytes + CountBytes + AtlasTableBytes + CountBytes;
    constexpr usize LodOffset = KeyBytes;
    constexpr usize AtlasOffset = LodOffset + 4;
    constexpr usize MaskOffset = AtlasOffset + 4 + VectorBytes * (2 + 2 * LightmapCoefficientCount);
    constexpr usize LightCountOffset = MaskOffset + 1 + VectorBytes;
    constexpr usize InstanceBytes = LightCountOffset + CountBytes;
    // 첫 인스턴스만 무관 광원이 둘이다.
    constexpr usize SecondInstance = FirstInstance + InstanceBytes + 2 * KeyBytes;
    constexpr usize ThirdInstance = SecondInstance + InstanceBytes;
    constexpr usize FirstLight = ThirdInstance + InstanceBytes + CountBytes;
    constexpr usize ChannelOffset = KeyBytes;
    constexpr usize StaticOffset = ChannelOffset + 4;
    constexpr usize DepthSizeOffset = StaticOffset + 1 + 16 * 8;
    constexpr usize LightBytes = DepthSizeOffset + 4 * 3;
    constexpr usize FirstVolume = FirstLight + 2 * LightBytes + CountBytes;
    constexpr usize DimensionsOffset = 16 + 6 * 8;
    constexpr usize FormatOffset = DimensionsOffset + 12;
    constexpr usize BrickSizeOffset = FormatOffset + 5;
    struct Patch {
        usize offset;
        uint32 value;
        usize bytes;
    };
    constexpr uint32 Outside = 0x7fffffffu;
    const Patch patches[] = {
        // 없는 atlas, atlas 없는 항목의 그림자, 모르는 그림자 채널이다.
        {FirstInstance + AtlasOffset, 2, 4},
        {FirstInstance + AtlasOffset, 0xfffffffeu, 4},
        {ThirdInstance + MaskOffset, 1, 1},
        {FirstInstance + MaskOffset, 0xff, 1},
        // LOD 순서와 겹친 항목이다.
        {FirstInstance + LodOffset, 3, 4},
        {FirstInstance + LodOffset, 2, 4},
        // 남은 byte보다 많은 광원 수다.
        {FirstInstance + LightCountOffset, Outside, 4},
        // 그림자 채널, bool 값, 깊이 맵 크기다.
        {FirstLight + ChannelOffset, StaticShadowChannelCount, 4},
        {FirstLight + StaticOffset, 2, 1},
        {FirstLight + DepthSizeOffset, 0, 4},
        {FirstLight + DepthSizeOffset, DepthSizeX + 1, 4},
        // 볼륨 차원과 형식과 벽돌 크기다.
        {FirstVolume + DimensionsOffset, 0xffffffffu, 4},
        {FirstVolume + DimensionsOffset, 3, 4},
        {FirstVolume + FormatOffset, static_cast<uint32>(graphics::PixelFormat::R8Unorm), 1},
        {FirstVolume + BrickSizeOffset, 0, 4},
        {FirstVolume + BrickSizeOffset, 4, 4}};

    SystemAllocator allocator;
    PartFixture fixture(allocator);
    Fill(fixture);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteLightingPart(fixture.part, fixture.bulk.View(), bytes).IsOk());
    const auto readWith = [&](const Patch& patch) {
        Array<uint8> broken(allocator);
        CHECK(broken.TryAppend(bytes.View()).IsOk());
        for (usize index = 0; index < patch.bytes; ++index) {
            broken[patch.offset + index] = static_cast<uint8>(patch.value >> (index * 8));
        }

        return ReadError(allocator, broken.View(), fixture.bulk.View());
    };

    // 자리가 맞는지 먼저 본다: 원래 값을 그대로 적으면 읽힌다.
    const Patch same[] = {{SecondInstance + LodOffset, 2, 4},
                          {FirstInstance + AtlasOffset, 1, 4},
                          {FirstInstance + MaskOffset, 5, 1},
                          {FirstLight + ChannelOffset, 3, 4},
                          {FirstLight + LightBytes + StaticOffset, 1, 1},
                          {FirstLight + DepthSizeOffset, DepthSizeX, 4},
                          {FirstVolume + DimensionsOffset, 2, 4},
                          {FirstVolume + BrickSizeOffset, 3, 4}};
    for (const Patch& patch : same) {
        CHECK(readWith(patch) == ErrorCode::None);
    }

    for (const Patch& patch : patches) {
        CHECK(readWith(patch) == ErrorCode::CorruptData);
    }

    // 빈 키다.
    for (const usize key : {FirstInstance, FirstLight}) {
        Array<uint8> broken(allocator);
        REQUIRE(broken.TryAppend(bytes.View()).IsOk());
        for (usize index = 0; index < KeyBytes; ++index) {
            broken[key + index] = 0;
        }

        CHECK(ReadError(allocator, broken.View(), fixture.bulk.View()) == ErrorCode::CorruptData);
    }
}

} // namespace rocks::test::lighting_part_tests_file
