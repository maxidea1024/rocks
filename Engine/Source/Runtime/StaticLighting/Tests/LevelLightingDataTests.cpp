// 레벨 조명 자료 에셋 시험(Docs/Design/Ignis 14.6.4절): 기본값, Validate(빈 자료·경계 안 값 통과,
// 규칙마다 위반 하나씩 CorruptData), 이분 탐색 찾기, 패키지 왕복(에디터·쿠킹 — atlas 텍스처 Hard
// 참조가 import로 풀림, bulk byte 보존, 쿠킹은 에디터 전용 필드 없음, 재저장 byte 같음), atlas
// 텍스처 설정 규칙(UE LightMap.cpp:1425–1895).
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Text/String.h>
#include <GraphicsTypes/PixelFormat.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/Lightmap/LightmapTextureSettings.h>
#include <StaticLighting/StaticLightingModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks::test::level_lighting_data_tests_file {

namespace {

// 시험 패키지 id다(조명 자료와 atlas 텍스처 넷).
constexpr uint64 LightingPackageId = 0x1a10;
constexpr uint64 HqTexturePackageId = 0x1a11;
constexpr uint64 LqTexturePackageId = 0x1a12;
constexpr uint64 SkyTexturePackageId = 0x1a13;
constexpr uint64 ShadowTexturePackageId = 0x1a14;

// bulk id다(0은 빈 ref라 1부터).
constexpr uint32 DepthBulkId = 1;
constexpr uint32 IndirectionBulkId = 2;
constexpr uint32 AmbientBulkId = 3;
constexpr uint32 ShadowingBulkId = 4;
// SH 층 여섯의 bulk id는 이 값부터 차례다(5–10).
constexpr uint32 ShBulkFirstId = 5;

// 깊이 맵 크기와 byte 수(half float 표본)다.
constexpr uint32 DepthSizeX = 3;
constexpr uint32 DepthSizeY = 2;
constexpr usize DepthBytes = DepthSizeX * DepthSizeY * 2;

// 볼륨 차원이다(indirection 2³ texel, 벽돌 하나 — brickSize 3에 여백 1을 더한 4³ texel).
constexpr int32 IndirectionExtent = 2;
constexpr int32 BrickExtent = 4;
constexpr int32 BrickSize = 3;
constexpr usize IndirectionTexels = 8;
constexpr usize BrickTexels = 64;

// UE 층 형식의 texel byte(ImportVolumetricLightmap.cpp:1075–1115)다. 시험은 형식 표를 다시 묻지
// 않고 이 값으로 기대 byte를 만든다.
constexpr usize FourByteTexel = 4;
constexpr usize OneByteTexel = 1;

// 시험 굽기 키다(A < B < C — high가 같고 low 오름차순).
constexpr uint64 KeyHigh = 0x10;

LightBakeKey KeyOf(uint64 low) noexcept {
    LightBakeKey key;
    key.high = KeyHigh;
    key.low = low;
    return key;
}

const LightBakeKey KeyA = KeyOf(1);
const LightBakeKey KeyB = KeyOf(2);
const LightBakeKey KeyC = KeyOf(3);

// 두 번째 볼륨 몫의 레벨 인스턴스 Guid다(빈 Guid 뒤).
constexpr Guid SecondLevelInstance = {0, 1};

// 게시 번호다.
constexpr Guid PublishId = {0x505542, 9};

#if ROCKS_WITH_EDITOR_DATA
// 굽기 때 있던 Level 둘이다(오름차순).
constexpr Guid BakedLevelA = {0x4c564c, 1};
constexpr Guid BakedLevelB = {0x4c564c, 2};
#endif

// Validate·왕복이 같이 쓰는 bulk ref 묶음이다.
struct LightingBulk {
    BulkDataRef depth;
    BulkDataRef indirection;
    BulkDataRef ambient;
    BulkDataRef sh[VolumeLightmapShLayerCount];
    BulkDataRef shadowing;
};

// byte 없이 id·크기만 있는 ref다(Validate는 byte를 읽지 않는다).
BulkDataRef FakeBulk(uint32 id, usize bytes) noexcept {
    BulkDataRef ref;
    ref.bulkId = id;
    ref.rawBytes = bytes;
    return ref;
}

LightingBulk FakeLightingBulk() noexcept {
    LightingBulk bulk;
    bulk.depth = FakeBulk(DepthBulkId, DepthBytes);
    bulk.indirection = FakeBulk(IndirectionBulkId, IndirectionTexels * FourByteTexel);
    bulk.ambient = FakeBulk(AmbientBulkId, BrickTexels * FourByteTexel);
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        bulk.sh[index] = FakeBulk(ShBulkFirstId + index, BrickTexels * FourByteTexel);
    }

    bulk.shadowing = FakeBulk(ShadowingBulkId, BrickTexels * OneByteTexel);
    return bulk;
}

VolumeLightmapLayer LayerOf(graphics::PixelFormat format, const BulkDataRef& data) noexcept {
    VolumeLightmapLayer layer;
    layer.pixelFormat = static_cast<uint8>(format);
    layer.data = data;
    return layer;
}

// 조명 자료 형식을 등록한 에셋 환경과 그 안의 조명 자료 하나다.
struct LightingRig {
    explicit LightingRig(PackageKind kind = PackageKind::Editor) noexcept {
        if (!env.Ready() || !RegisterStaticLightingTypes(env.modules)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(LightingPackageId), kind);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        handle = asset_test::Make<LevelLightingData>(
            registry, GeneratedType<LevelLightingData>::Id(), package.Handle(), "");
        data = asset_test::Pointer<LevelLightingData>(registry, handle);
    }

    bool Ready() const noexcept {
        return data != nullptr;
    }

    asset_test::AssetEnv env;
    RootRef<Package> package;
    ObjectHandle handle;
    LevelLightingData* data = nullptr;
};

// 인스턴스 표: (A,0) atlas 0, (A,1) atlas 없음, (B,0) atlas 0 — 경계 값(mask 0x0f)을 포함한다.
bool FillInstances(LevelLightingData& data, Allocator& allocator) noexcept {
    struct Row {
        LightBakeKey key;
        uint32 lod;
        int32 atlas;
        uint8 mask;
    };

    const Row rows[] = {{KeyA, 0, 0, 0x05}, {KeyA, 1, NoLightmapAtlas, 0}, {KeyB, 0, 0, 0x0f}};
    for (const Row& row : rows) {
        auto made = data.instances.TryEmplaceBack(allocator);
        if (!made) {
            return false;
        }

        LightmapInstanceEntry& entry = *made.Value();
        entry.key = row.key;
        entry.lod = row.lod;
        entry.atlas = row.atlas;
        entry.shadowChannelMask = row.mask;
        entry.lightmapCoordinateScaleBias = Vec4(0.5f, 0.5f, 0.25f, 0.25f);
        entry.shadowmapCoordinateScaleBias = Vec4(0.5f, 0.25f, 0.0f, 0.5f);
        for (usize index = 0; index < LightmapCoefficientCount; ++index) {
            const float value = static_cast<float>(index + 1);
            entry.scaleVectors[index] = Vec4(value, value * 2.0f, value * 3.0f, value * 4.0f);
            entry.addVectors[index] = Vec4(-value, 0.125f, 0.25f, 0.375f);
        }

        entry.invUniformPenumbraSize = Vec4(0.1f, 0.2f, 0.3f, 0.4f);
        if (!entry.irrelevantLights.TryPushBack(KeyC)) {
            return false;
        }

#if ROCKS_WITH_EDITOR_DATA
        entry.inputFingerprint = 0x1100 + row.lod;
        if (!entry.relevantStaticLights.TryPushBack(KeyA)) {
            return false;
        }
#endif
    }

    return true;
}

// 광원 표: A는 채널 0과 깊이 맵, B는 마지막 채널 3과 빈 깊이 맵이다.
bool FillLights(LevelLightingData& data, const LightingBulk& bulk) noexcept {
    LightBakeLightEntry first;
    first.key = KeyA;
    first.shadowMapChannel = 0;
    first.hasStaticLighting = true;
    first.depthMap.worldToLight.m[12] = 100.0;
    first.depthMap.worldToLight.m[13] = -200.0;
    first.depthMap.sizeX = DepthSizeX;
    first.depthMap.sizeY = DepthSizeY;
    first.depthMap.depthSamples = bulk.depth;
    LightBakeLightEntry second;
    second.key = KeyB;
    second.shadowMapChannel = static_cast<int32>(StaticShadowChannelCount) - 1;
#if ROCKS_WITH_EDITOR_DATA
    first.inputFingerprint = 0x2201;
    second.inputFingerprint = 0x2202;
#endif
    return data.lights.TryPushBack(first).IsOk() && data.lights.TryPushBack(second).IsOk();
}

// 볼륨 표: 빈 Guid(이 Level) 몫은 층 일부가 찬 벽돌, 두 번째 몫은 벽돌 없음이다.
bool FillVolumes(LevelLightingData& data, Allocator& allocator, const LightingBulk& bulk) noexcept {
    auto made = data.volumes.TryEmplaceBack(allocator);
    if (!made) {
        return false;
    }

    VolumeLightmapData& volume = made.Value()->data;
    volume.bounds = Box<double>(Vec3d(-100.0, -200.0, -300.0), Vec3d(100.0, 200.0, 300.0));
    volume.indirectionDimensions = IntVec3(IndirectionExtent, IndirectionExtent, IndirectionExtent);
    volume.indirection = LayerOf(graphics::PixelFormat::RGBA8Uint, bulk.indirection);
    volume.brickSize = BrickSize;
    volume.brickDataDimensions = IntVec3(BrickExtent, BrickExtent, BrickExtent);
    volume.ambientVector = LayerOf(graphics::PixelFormat::RG11B10Ufloat, bulk.ambient);
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        volume.shCoefficients[index] = LayerOf(graphics::PixelFormat::BGRA8Unorm, bulk.sh[index]);
    }

    volume.directionalLightShadowing = LayerOf(graphics::PixelFormat::R8Unorm, bulk.shadowing);
    if (!volume.subLevelBrickPositions.TryPushBack(IntVec3(1, 2, 3)) ||
        !volume.indirectionOriginalValues.TryPushBack(7u) ||
        !volume.indirectionOriginalValues.TryPushBack(9u)) {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (!volume.includedStaticLights.TryPushBack(KeyA) ||
        !volume.includedStaticLights.TryPushBack(KeyB)) {
        return false;
    }
#endif

    auto second = data.volumes.TryEmplaceBack(allocator);
    if (!second) {
        return false;
    }

    second.Value()->levelInstance = SecondLevelInstance;
    return true;
}

// 값 표 셋(atlas 제외)을 채운다.
bool FillTables(LevelLightingData& data, Allocator& allocator, const LightingBulk& bulk) noexcept {
    return FillInstances(data, allocator) && FillLights(data, bulk) &&
           FillVolumes(data, allocator, bulk);
}

// atlas 하나(참조 없음)와 값 표를 채운 유효 자료다.
bool FillValid(LightingRig& rig) noexcept {
    ObjectRegistry& registry = *rig.env.source;
    return asset_test::WithBorrow<LevelLightingData>(
        registry, rig.handle, [&](LevelLightingData& value) noexcept {
            return registry.AddElement(registry.OwnerAccess(), rig.handle, value.atlases).IsOk() &&
                   FillTables(value, rig.env.allocator, FakeLightingBulk());
        });
}

// 유효 자료에 mutate 하나를 가하면 Validate가 CorruptData인지 본다.
template <class Mutate>
void CheckCorrupt(Mutate&& mutate) noexcept {
    LightingRig rig;
    REQUIRE(rig.Ready());
    REQUIRE(FillValid(rig));
    REQUIRE(rig.data->Validate());
    mutate(*rig.data);
    const Result<void> result = rig.data->Validate();
    CHECK(!result);
    if (!result) {
        CHECK(result.Error() == ErrorCode::CorruptData);
    }
}

} // namespace

TEST(StaticLighting_LevelLightingDataDefaults) {
    LightingRig rig;
    REQUIRE(rig.Ready());
    const LevelLightingData& data = *rig.data;
    CHECK(data.formatVersion == LevelLightingDataFormatVersion);
    CHECK(data.publishId == Guid{});
    CHECK(data.atlases.Size() == 0);
    CHECK(data.instances.IsEmpty());
    CHECK(data.lights.IsEmpty());
    CHECK(data.volumes.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(data.bakeSceneRevision == ContentHash{});
    CHECK(data.checksum == ContentHash{});
    CHECK(data.seed == 0);
    CHECK(data.backendVersion.View().IsEmpty());
    CHECK(data.levelFingerprint == 0);
    CHECK(data.bakedBackend == LightBakeBackend::Cpu);
    CHECK(data.bakedQuality == LightBakeQuality::Medium);
    CHECK(data.bakedSettings == LightBakeWorldSettings{});
#endif
    CHECK(data.Validate());
    CHECK(data.FindInstance(KeyA, 0) == nullptr);
    CHECK(data.FindLight(KeyA) == nullptr);
    CHECK(data.FindVolume(Guid{}) == nullptr);
}

// 경계 안 값(atlas −1·마지막 번호, mask 0x0f, 채널 −1·3, 빈 깊이 맵, 빈 층, 벽돌 없는 볼륨, BGRA8·
// RGBA8 둘 다)은 통과한다.
TEST(StaticLighting_LevelLightingDataValidateAcceptsBoundaries) {
    LightingRig rig;
    REQUIRE(rig.Ready());
    REQUIRE(FillValid(rig));
    LevelLightingData& data = *rig.data;
    CHECK(data.Validate());
    data.lights[1].shadowMapChannel = NoShadowMapChannel;
    CHECK(data.Validate());
    data.volumes[0].data.shCoefficients[1] =
        LayerOf(graphics::PixelFormat::RGBA8Unorm, FakeBulk(6, BrickTexels * FourByteTexel));
    CHECK(data.Validate());
    // 하위 레벨의 자료는 색인 대신 벽돌마다의 색인 자리를 갖는다.
    data.volumes[0].data.indirection = {};
    data.volumes[0].data.subLevelBrickPositions[0] = IntVec3(1, 0, 1);
    data.volumes[0].data.skyBentNormal =
        LayerOf(graphics::PixelFormat::BGRA8Unorm, FakeBulk(7, BrickTexels * FourByteTexel));
    CHECK(data.Validate());
}

TEST(StaticLighting_LevelLightingDataValidateRejectsHeaderAndInstances) {
    CheckCorrupt([](LevelLightingData& data) { data.formatVersion = 0; });
    // 판 1(설정 snapshot 칸이 없던 IG1 자료)은 옮기지 않고 거부한다(14.8.1절, IGD32).
    CheckCorrupt([](LevelLightingData& data) { data.formatVersion = 1; });
    // 판 2는 지문 정의 버전과 구운 Level 목록이 없다(14.9.10절).
    CheckCorrupt([](LevelLightingData& data) { data.formatVersion = 2; });
    // 판 3은 인스턴스 항목의 주인이 없다.
    CheckCorrupt([](LevelLightingData& data) { data.formatVersion = 3; });
#if ROCKS_WITH_EDITOR_DATA
    // 실제로 쓴 백엔드만 담는다(Auto·범위 밖 거부), 등급도 범위 안이어야 한다.
    CheckCorrupt([](LevelLightingData& data) { data.bakedBackend = LightBakeBackend::Auto; });
    CheckCorrupt(
        [](LevelLightingData& data) { data.bakedBackend = static_cast<LightBakeBackend>(3); });
    CheckCorrupt(
        [](LevelLightingData& data) { data.bakedQuality = static_cast<LightBakeQuality>(4); });
#endif
    CheckCorrupt(
        [](LevelLightingData& data) { data.formatVersion = LevelLightingDataFormatVersion + 1; });
    CheckCorrupt([](LevelLightingData& data) { data.instances[0].key = LightBakeKey{}; });
    // 같은 (key, lod) 중복과 역순.
    CheckCorrupt([](LevelLightingData& data) { data.instances[1].lod = 0; });
    CheckCorrupt([](LevelLightingData& data) { data.instances[2].key = KeyOf(0); });
    // atlas는 −1 또는 atlases 번호(하나뿐이라 0)다.
    CheckCorrupt([](LevelLightingData& data) { data.instances[0].atlas = 1; });
    CheckCorrupt([](LevelLightingData& data) { data.instances[0].atlas = NoLightmapAtlas - 1; });
    // mask는 bit 0–3만이다.
    CheckCorrupt([](LevelLightingData& data) { data.instances[2].shadowChannelMask = 0x10; });
    CheckCorrupt([](LevelLightingData& data) { data.instances[2].shadowChannelMask = 0x80; });
    // atlas가 없으면 그림자 채널도 없다.
    CheckCorrupt([](LevelLightingData& data) { data.instances[1].shadowChannelMask = 0x01; });
}

TEST(StaticLighting_LevelLightingDataValidateRejectsLights) {
    CheckCorrupt([](LevelLightingData& data) { data.lights[0].key = LightBakeKey{}; });
    CheckCorrupt([](LevelLightingData& data) { data.lights[1].key = KeyA; });
    CheckCorrupt([](LevelLightingData& data) { data.lights[1].key = KeyOf(0); });
    CheckCorrupt([](LevelLightingData& data) {
        data.lights[1].shadowMapChannel = static_cast<int32>(StaticShadowChannelCount);
    });
    CheckCorrupt(
        [](LevelLightingData& data) { data.lights[1].shadowMapChannel = NoShadowMapChannel - 1; });
    // 깊이 맵: byte 수 불일치, 한 축만 0, 빈 차원에 남은 bulk·byte 수.
    CheckCorrupt(
        [](LevelLightingData& data) { data.lights[0].depthMap.depthSamples.rawBytes -= 1; });
    CheckCorrupt([](LevelLightingData& data) { data.lights[0].depthMap.sizeX = 0; });
    CheckCorrupt([](LevelLightingData& data) { data.lights[0].depthMap.depthSamples = {}; });
    CheckCorrupt([](LevelLightingData& data) {
        data.lights[1].depthMap.depthSamples = FakeBulk(8, DepthBytes);
    });
    CheckCorrupt(
        [](LevelLightingData& data) { data.lights[1].depthMap.depthSamples.rawBytes = 2; });
    // sizeX × sizeY × 2가 uint64를 넘쳐 감기면 65536과 같아진다(넘침은 손상이다).
    CheckCorrupt([](LevelLightingData& data) {
        data.lights[0].depthMap.sizeX = 2147516416u;
        data.lights[0].depthMap.sizeY = 4294901761u;
        data.lights[0].depthMap.depthSamples.rawBytes = 65536;
    });
}

TEST(StaticLighting_LevelLightingDataValidateRejectsVolumes) {
    // 순서: 중복과 역순.
    CheckCorrupt([](LevelLightingData& data) { data.volumes[1].levelInstance = Guid{}; });
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].levelInstance = Guid{0, 2}; });
    // 차원: 음수, 벽돌 크기 음수.
    CheckCorrupt(
        [](LevelLightingData& data) { data.volumes[0].data.indirectionDimensions.x = -1; });
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].data.brickDataDimensions.z = -1; });
    CheckCorrupt([](LevelLightingData& data) { data.volumes[1].data.brickSize = -1; });
    // 형식: 층마다 받지 않는 형식.
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.indirection.pixelFormat =
            static_cast<uint8>(graphics::PixelFormat::RGBA8Unorm);
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.ambientVector.pixelFormat =
            static_cast<uint8>(graphics::PixelFormat::RGBA8Unorm);
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.shCoefficients[0].pixelFormat =
            static_cast<uint8>(graphics::PixelFormat::RGBA8Uint);
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.directionalLightShadowing.pixelFormat =
            static_cast<uint8>(graphics::PixelFormat::BGRA8Unorm);
    });
    // byte 수: texel 수 × texel byte와 다름, 빈 층에 남은 byte 수, 차원 0인데 찬 층.
    CheckCorrupt(
        [](LevelLightingData& data) { data.volumes[0].data.indirection.data.rawBytes += 1; });
    CheckCorrupt(
        [](LevelLightingData& data) { data.volumes[0].data.shCoefficients[0].data.rawBytes = 4; });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.skyBentNormal.data.rawBytes = BrickTexels * FourByteTexel;
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.brickDataDimensions = IntVec3(0, BrickExtent, BrickExtent);
    });
    // 벽돌 atlas 차원은 (brickSize + 1)의 배수이고 한 축 256 벽돌 이하다(UE 배치).
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.brickDataDimensions = IntVec3(BrickExtent + 1, BrickExtent, 2);
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.brickDataDimensions = IntVec3(BrickExtent * 257, 1, BrickExtent);
    });
    // 곱이 넘쳐 0으로 감기는 차원(2^20 × 2^20 × 2^22 texel × 4 byte = 2^64)과 빈 byte 수.
    CheckCorrupt([](LevelLightingData& data) {
        VolumeLightmapData& volume = data.volumes[0].data;
        volume.indirectionDimensions = IntVec3(1048576, 1048576, 4194304);
        volume.indirection.data.rawBytes = 0;
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.indirectionDimensions = IntVec3(2147483647, 2147483647, 2147483647);
    });
    // 벽돌이 있으면 indirection·ambient·SH 여섯·directional 가림이 모두 찬다(하늘만 조건부).
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].data.indirection = {}; });
    // 하위 레벨의 자료는 색인 없이 벽돌마다의 색인 자리를 갖는다(자리는 차원 안, 벽돌 수 이하).
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.indirection = {};
        data.volumes[0].data.subLevelBrickPositions.Clear();
    });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[0].data.indirection = {};
        data.volumes[0].data.subLevelBrickPositions[0] = IntVec3(0, 0, 0);
        CHECK(data.volumes[0].data.subLevelBrickPositions.TryPushBack(IntVec3(1, 1, 1)).IsOk());
    });
    // 자리는 (z, y, x) 순이고 겹치지 않는다. 벽돌 두 개짜리 atlas로 본다.
    const auto withPositions = [](LevelLightingData& data, const IntVec3& first,
                                  const IntVec3& second) noexcept {
        constexpr usize Texels = BrickTexels * 2;
        VolumeLightmapData& volume = data.volumes[0].data;
        volume.indirection = {};
        volume.brickDataDimensions.x = BrickExtent * 2;
        volume.ambientVector.data = FakeBulk(20, Texels * FourByteTexel);
        for (VolumeLightmapLayer& layer : volume.shCoefficients) {
            layer.data = FakeBulk(21, Texels * FourByteTexel);
        }

        volume.directionalLightShadowing.data = FakeBulk(22, Texels);
        volume.subLevelBrickPositions[0] = first;
        CHECK(volume.subLevelBrickPositions.TryPushBack(second).IsOk());
    };
    {
        LightingRig rig;
        REQUIRE((rig.Ready() && FillValid(rig)));
        withPositions(*rig.data, IntVec3(1, 0, 0), IntVec3(0, 1, 0));
        CHECK(rig.data->Validate());
    }

    CheckCorrupt(
        [&](LevelLightingData& data) { withPositions(data, IntVec3(0, 1, 0), IntVec3(1, 0, 0)); });
    CheckCorrupt(
        [&](LevelLightingData& data) { withPositions(data, IntVec3(0, 0, 1), IntVec3(1, 1, 0)); });
    CheckCorrupt(
        [&](LevelLightingData& data) { withPositions(data, IntVec3(1, 1, 0), IntVec3(1, 1, 0)); });
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].data.ambientVector = {}; });
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].data.shCoefficients[5] = {}; });
    CheckCorrupt(
        [](LevelLightingData& data) { data.volumes[0].data.directionalLightShadowing = {}; });
    // 벽돌 없음(brickSize 0)인데 벽돌 층이 찼다.
    CheckCorrupt([](LevelLightingData& data) { data.volumes[0].data.brickSize = 0; });
    CheckCorrupt([](LevelLightingData& data) {
        data.volumes[1].data.directionalLightShadowing =
            LayerOf(graphics::PixelFormat::R8Unorm, FakeBulk(9, 0));
    });
}

TEST(StaticLighting_LevelLightingDataFindUsesSortedTables) {
    LightingRig rig;
    REQUIRE(rig.Ready());
    REQUIRE(FillValid(rig));
    const LevelLightingData& data = *rig.data;
    CHECK(data.FindInstance(KeyA, 0) == &data.instances[0]);
    CHECK(data.FindInstance(KeyA, 1) == &data.instances[1]);
    CHECK(data.FindInstance(KeyB, 0) == &data.instances[2]);
    CHECK(data.FindInstance(KeyA, 2) == nullptr);
    CHECK(data.FindInstance(KeyB, 1) == nullptr);
    CHECK(data.FindInstance(KeyOf(0), 0) == nullptr);
    CHECK(data.FindInstance(KeyC, 0) == nullptr);
    CHECK(data.FindLight(KeyA) == &data.lights[0]);
    CHECK(data.FindLight(KeyB) == &data.lights[1]);
    CHECK(data.FindLight(KeyC) == nullptr);
    CHECK(data.FindLight(KeyOf(0)) == nullptr);
    CHECK(data.FindVolume(Guid{}) == &data.volumes[0]);
    CHECK(data.FindVolume(SecondLevelInstance) == &data.volumes[1]);
    CHECK(data.FindVolume(Guid{0, 2}) == nullptr);
}

namespace {

// 왕복 시험의 bulk byte다(id마다 다른 무늬).
struct LightingBulkBytes {
    explicit LightingBulkBytes(Allocator& allocator) noexcept
        : depth(allocator), indirection(allocator), ambient(allocator), sh(allocator),
          shadowing(allocator) {
    }

    bool Fill() noexcept {
        return Pattern(depth, DepthBytes, 0x11) &&
               Pattern(indirection, IndirectionTexels * FourByteTexel, 0x22) &&
               Pattern(ambient, BrickTexels * FourByteTexel, 0x33) &&
               Pattern(sh, BrickTexels * FourByteTexel, 0x44) &&
               Pattern(shadowing, BrickTexels * OneByteTexel, 0x55);
    }

    static bool Pattern(Array<uint8>& bytes, usize size, uint8 seed) noexcept {
        if (!bytes.TryResize(size)) {
            return false;
        }

        for (usize index = 0; index < size; ++index) {
            bytes[index] = static_cast<uint8>(seed + index * 7);
        }

        return true;
    }

    Array<uint8> depth;
    Array<uint8> indirection;
    Array<uint8> ambient;
    Array<uint8> sh;
    Array<uint8> shadowing;
};

// atlas 텍스처 패키지 id다(필드 순서 hq·lq·sky·shadow).
constexpr uint64 TexturePackageIds[] = {HqTexturePackageId, LqTexturePackageId, SkyTexturePackageId,
                                        ShadowTexturePackageId};
constexpr usize AtlasTextureCount = 4;

// registry에 id 패키지와 그 대표 Texture2D를 만든다.
ObjectHandle MakeTexture(ObjectRegistry& registry, uint64 id, PackageKind kind,
                         RootRef<Package>& package) noexcept {
    auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id), kind);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(), package.Handle(),
                                       "");
}

// atlas 하나(텍스처 넷 참조)와 값 표, 에디터 머리를 채운다.
bool FillRoundTrip(LightingRig& rig, const ObjectHandle (&textures)[AtlasTextureCount],
                   const LightingBulk& bulk) noexcept {
    ObjectRegistry& registry = *rig.env.source;
    const ObjectAccessContext& access = registry.OwnerAccess();
    const Span<const uint8> revisionSeed(reinterpret_cast<const uint8*>("revision"), 8);
    const Span<const uint8> checksumSeed(reinterpret_cast<const uint8*>("checksum"), 8);
    return asset_test::WithBorrow<LevelLightingData>(
        registry, rig.handle, [&](LevelLightingData& value) noexcept {
            auto at = registry.AddElement(access, rig.handle, value.atlases);
            if (!at) {
                return false;
            }

            const usize index = at.Value();
            LightmapAtlas& atlas = value.atlases[index];
            if (!registry
                     .SetElementReference(access, rig.handle, value.atlases, index,
                                          atlas.hqCoefficients, textures[0])
                     .IsOk() ||
                !registry
                     .SetElementReference(access, rig.handle, value.atlases, index,
                                          atlas.lqCoefficients, textures[1])
                     .IsOk() ||
                !registry
                     .SetElementReference(access, rig.handle, value.atlases, index,
                                          atlas.skyOcclusion, textures[2])
                     .IsOk() ||
                !registry
                     .SetElementReference(access, rig.handle, value.atlases, index,
                                          atlas.staticShadow, textures[3])
                     .IsOk()) {
                return false;
            }

            value.publishId = PublishId;
#if ROCKS_WITH_EDITOR_DATA
            value.bakeSceneRevision = ContentHasher::Hash(revisionSeed);
            value.checksum = ContentHasher::Hash(checksumSeed);
            value.seed = 0x5eed;
            value.levelFingerprint = 0xf1f2f3f4ull;
            value.bakedBackend = LightBakeBackend::Gpu;
            value.bakedQuality = LightBakeQuality::Production;
            value.bakedSettings.maxBounces = 7;
            value.bakedSettings.environmentColor = LinearColor{0.25f, 0.5f, 0.75f, 1.0f};
            value.bakedSettings.denoiser = LightBakeDenoiser::FireflyRemover;
            value.fingerprintVersion = 3;
            if (!value.backendVersion.TryAssign(StringView("Ignis.Cpu.1")).IsOk() ||
                !value.bakedLevels.TryPushBack(BakedLevelA).IsOk() ||
                !value.bakedLevels.TryPushBack(BakedLevelB).IsOk() ||
                !value.bakedLevelInstances.TryPushBack(BakedLevelB).IsOk()) {
                return false;
            }
#else
            (void)revisionSeed;
            (void)checksumSeed;
#endif
            return FillTables(value, rig.env.allocator, bulk);
        });
}

// loaded의 bulk가 원본 byte와 같은지다.
bool SameBulk(ObjectRegistry& registry, ObjectHandle package, const BulkDataRef& ref,
              const Array<uint8>& expected) noexcept {
    const Package* pointer = asset_test::Pointer<Package>(registry, package);
    if (pointer == nullptr) {
        return false;
    }

    auto bytes = pointer->BulkBytes(ref);
    return bytes && asset_test::SameBytes(bytes.Value(), expected.View());
}

// 값 표가 FillTables 그대로인지 본다(에디터 전용 필드는 editor일 때만 값, 아니면 기본).
void CheckTables(const LevelLightingData& loaded, bool editor) noexcept {
    REQUIRE(loaded.instances.Size() == 3);
    const LightmapInstanceEntry& first = loaded.instances[0];
    CHECK(first.key == KeyA);
    CHECK(first.lod == 0);
    CHECK(first.atlas == 0);
    CHECK(first.shadowChannelMask == 0x05);
    CHECK(first.lightmapCoordinateScaleBias == Vec4(0.5f, 0.5f, 0.25f, 0.25f));
    CHECK(first.shadowmapCoordinateScaleBias == Vec4(0.5f, 0.25f, 0.0f, 0.5f));
    CHECK(first.scaleVectors[3] == Vec4(4.0f, 8.0f, 12.0f, 16.0f));
    CHECK(first.addVectors[2] == Vec4(-3.0f, 0.125f, 0.25f, 0.375f));
    CHECK(first.invUniformPenumbraSize == Vec4(0.1f, 0.2f, 0.3f, 0.4f));
    REQUIRE(first.irrelevantLights.Size() == 1);
    CHECK(first.irrelevantLights[0] == KeyC);
    CHECK(loaded.instances[1].atlas == NoLightmapAtlas);
    CHECK(loaded.instances[2].key == KeyB);
    CHECK(loaded.instances[2].shadowChannelMask == 0x0f);

    REQUIRE(loaded.lights.Size() == 2);
    const LightBakeLightEntry& light = loaded.lights[0];
    CHECK(light.key == KeyA);
    CHECK(light.shadowMapChannel == 0);
    CHECK(light.hasStaticLighting);
    CHECK(light.depthMap.worldToLight.m[0] == 1.0);
    CHECK(light.depthMap.worldToLight.m[12] == 100.0);
    CHECK(light.depthMap.worldToLight.m[13] == -200.0);
    CHECK(light.depthMap.sizeX == DepthSizeX);
    CHECK(light.depthMap.sizeY == DepthSizeY);
    CHECK(light.depthMap.depthSamples.rawBytes == DepthBytes);
    CHECK(loaded.lights[1].shadowMapChannel == 3);
    CHECK(!loaded.lights[1].hasStaticLighting);
    CHECK(loaded.lights[1].depthMap.IsEmpty());

    REQUIRE(loaded.volumes.Size() == 2);
    const VolumeLightmapData& volume = loaded.volumes[0].data;
    CHECK(loaded.volumes[0].levelInstance == Guid{});
    CHECK(volume.bounds.min == Vec3d(-100.0, -200.0, -300.0));
    CHECK(volume.bounds.max == Vec3d(100.0, 200.0, 300.0));
    CHECK(volume.indirectionDimensions ==
          IntVec3(IndirectionExtent, IndirectionExtent, IndirectionExtent));
    CHECK(volume.indirection.Format() == graphics::PixelFormat::RGBA8Uint);
    CHECK(volume.brickSize == BrickSize);
    CHECK(volume.brickDataDimensions == IntVec3(BrickExtent, BrickExtent, BrickExtent));
    CHECK(volume.ambientVector.Format() == graphics::PixelFormat::RG11B10Ufloat);
    for (const VolumeLightmapLayer& layer : volume.shCoefficients) {
        CHECK(layer.Format() == graphics::PixelFormat::BGRA8Unorm);
    }

    // 하늘 bent normal만 조건부 층이다(Stationary sky light 없음 — 빈 층).
    CHECK(volume.skyBentNormal.IsEmpty());
    CHECK(volume.directionalLightShadowing.Format() == graphics::PixelFormat::R8Unorm);
    REQUIRE(volume.subLevelBrickPositions.Size() == 1);
    CHECK(volume.subLevelBrickPositions[0] == IntVec3(1, 2, 3));
    REQUIRE(volume.indirectionOriginalValues.Size() == 2);
    CHECK(volume.indirectionOriginalValues[1] == 9u);
    CHECK(loaded.volumes[1].levelInstance == SecondLevelInstance);
    CHECK(loaded.volumes[1].data.brickSize == 0);

#if ROCKS_WITH_EDITOR_DATA
    if (editor) {
        CHECK(first.inputFingerprint == 0x1100);
        CHECK(loaded.instances[1].inputFingerprint == 0x1101);
        REQUIRE(first.relevantStaticLights.Size() == 1);
        CHECK(first.relevantStaticLights[0] == KeyA);
        CHECK(light.inputFingerprint == 0x2201);
        REQUIRE(volume.includedStaticLights.Size() == 2);
        CHECK(volume.includedStaticLights[1] == KeyB);
    } else {
        // 쿠킹 패키지에는 에디터 전용 필드가 없다(읽으면 기본값).
        CHECK(first.inputFingerprint == 0);
        CHECK(first.relevantStaticLights.IsEmpty());
        CHECK(light.inputFingerprint == 0);
        CHECK(volume.includedStaticLights.IsEmpty());
    }
#else
    (void)editor;
#endif
}

// 왕복 하나: 쓰고, atlas 텍스처를 target에 만들어 import를 잇고, 읽고, 값·bulk byte를 보고, 다시
// 써서 같은 byte인지 본다.
void CheckRoundTrip(PackageKind kind) noexcept {
    LightingRig rig(kind);
    REQUIRE(rig.Ready());
    RootRef<Package> sourceTexturePackages[AtlasTextureCount];
    ObjectHandle sourceTextures[AtlasTextureCount];
    for (usize index = 0; index < AtlasTextureCount; ++index) {
        sourceTextures[index] = MakeTexture(*rig.env.source, TexturePackageIds[index], kind,
                                            sourceTexturePackages[index]);
        REQUIRE(!sourceTextures[index].IsNull());
    }

    LightingBulkBytes bytes(rig.env.allocator);
    REQUIRE(bytes.Fill());
    asset_test::TestBulkSource bulkSource;
    LightingBulk bulk;
    bulk.depth = bulkSource.Add(DepthBulkId, bytes.depth.View());
    bulk.indirection = bulkSource.Add(IndirectionBulkId, bytes.indirection.View());
    bulk.ambient = bulkSource.Add(AmbientBulkId, bytes.ambient.View());
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        bulk.sh[index] = bulkSource.Add(ShBulkFirstId + index, bytes.sh.View());
    }

    bulk.shadowing = bulkSource.Add(ShadowingBulkId, bytes.shadowing.View());
    REQUIRE(FillRoundTrip(rig, sourceTextures, bulk));
    REQUIRE(rig.data->Validate());

    PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    options.bulkSource = &bulkSource;
    ObjectRegistry& source = *rig.env.source;
    const Array<uint8> first =
        asset_test::Write(rig.env.allocator, source, rig.package.Handle(), options);
    REQUIRE(!first.IsEmpty());
    const Array<uint8> again =
        asset_test::Write(rig.env.allocator, source, rig.package.Handle(), options);
    CHECK(asset_test::SameBytes(first.View(), again.View()));

    ObjectRegistry& target = *rig.env.target;
    RootRef<Package> targetTexturePackages[AtlasTextureCount];
    ObjectHandle targetTextures[AtlasTextureCount];
    asset_test::TestResolver resolver;
    for (usize index = 0; index < AtlasTextureCount; ++index) {
        targetTextures[index] =
            MakeTexture(target, TexturePackageIds[index], kind, targetTexturePackages[index]);
        REQUIRE(!targetTextures[index].IsNull());
        resolver.Add(asset_test::FixedId(TexturePackageIds[index]),
                     targetTexturePackages[index].Handle());
    }

    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, first.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(asset_test::LoadAll(rig.env, target, files, kind, &resolver, roots, handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const LevelLightingData* loaded = asset_test::Pointer<LevelLightingData>(target, found.Value());
    REQUIRE(loaded != nullptr);
    CHECK(loaded->Id() == asset_test::FixedId(LightingPackageId));
    CHECK(loaded->formatVersion == LevelLightingDataFormatVersion);
    // 쿠킹한 자료에도 남는다.
    CHECK(loaded->publishId == PublishId);
    CHECK(loaded->Validate());
    REQUIRE(loaded->atlases.Size() == 1);
    const LightmapAtlas& atlas = loaded->atlases[0];
    CHECK(atlas.hqCoefficients.Handle() == targetTextures[0]);
    CHECK(atlas.lqCoefficients.Handle() == targetTextures[1]);
    CHECK(atlas.skyOcclusion.Handle() == targetTextures[2]);
    CHECK(atlas.staticShadow.Handle() == targetTextures[3]);
    const bool editor = kind == PackageKind::Editor;
    CheckTables(*loaded, editor);
#if ROCKS_WITH_EDITOR_DATA
    if (editor) {
        CHECK(loaded->seed == 0x5eed);
        CHECK(loaded->levelFingerprint == 0xf1f2f3f4ull);
        CHECK(loaded->backendVersion.View() == StringView("Ignis.Cpu.1"));
        CHECK(loaded->bakeSceneRevision == rig.data->bakeSceneRevision);
        CHECK(loaded->checksum == rig.data->checksum);
        CHECK(loaded->bakeSceneRevision != loaded->checksum);
        CHECK(loaded->bakedBackend == LightBakeBackend::Gpu);
        CHECK(loaded->bakedQuality == LightBakeQuality::Production);
        CHECK(loaded->bakedSettings == rig.data->bakedSettings);
        CHECK(loaded->bakedSettings.maxBounces == 7);
        CHECK(loaded->fingerprintVersion == 3);
        REQUIRE(loaded->bakedLevels.Size() == 2);
        CHECK(loaded->bakedLevels[0] == BakedLevelA && loaded->bakedLevels[1] == BakedLevelB);
        REQUIRE(loaded->bakedLevelInstances.Size() == 1);
        CHECK(loaded->bakedLevelInstances[0] == BakedLevelB);
    } else {
        CHECK(loaded->seed == 0);
        CHECK(loaded->bakedBackend == LightBakeBackend::Cpu);
        CHECK(loaded->bakedSettings == LightBakeWorldSettings{});
        CHECK(loaded->levelFingerprint == 0);
        CHECK(loaded->fingerprintVersion == 0 && loaded->bakedLevels.IsEmpty());
        CHECK(loaded->bakedLevelInstances.IsEmpty());
        CHECK(loaded->backendVersion.View().IsEmpty());
        CHECK(loaded->bakeSceneRevision == ContentHash{});
    }
#endif

    const VolumeLightmapData& volume = loaded->volumes[0].data;
    CHECK(SameBulk(target, handles[0], loaded->lights[0].depthMap.depthSamples, bytes.depth));
    CHECK(SameBulk(target, handles[0], volume.indirection.data, bytes.indirection));
    CHECK(SameBulk(target, handles[0], volume.ambientVector.data, bytes.ambient));
    for (const VolumeLightmapLayer& layer : volume.shCoefficients) {
        CHECK(SameBulk(target, handles[0], layer.data, bytes.sh));
    }

    CHECK(SameBulk(target, handles[0], volume.directionalLightShadowing.data, bytes.shadowing));

    auto contents =
        ReadPackage(rig.env.allocator, first.View(), asset_test::LoadOptions(kind).read);
    REQUIRE(contents);
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(rig.env.allocator, target, handles[0], contents.Value());
    CHECK(asset_test::SameBytes(first.View(), resaved.View()));
}

} // namespace

TEST(StaticLighting_LevelLightingDataPackageRoundTripEditor) {
    CheckRoundTrip(PackageKind::Editor);
}

TEST(StaticLighting_LevelLightingDataPackageRoundTripCooked) {
    CheckRoundTrip(PackageKind::Cooked);
}

TEST(StaticLighting_LightmapTextureKindNames) {
    CHECK(LightmapTextureKindName(LightmapTextureKind::HqCoefficients) ==
          StringView("HqCoefficients"));
    CHECK(LightmapTextureKindName(LightmapTextureKind::LqCoefficients) ==
          StringView("LqCoefficients"));
    CHECK(LightmapTextureKindName(LightmapTextureKind::SkyOcclusion) == StringView("SkyOcclusion"));
    CHECK(LightmapTextureKindName(LightmapTextureKind::StaticShadow) == StringView("StaticShadow"));
    CHECK(LightmapTextureKindName(static_cast<LightmapTextureKind>(4)).IsEmpty());
}

#if ROCKS_WITH_EDITOR_DATA
// UE LightMap.cpp:1425–1895 규칙: sRGB 끔, LeaveExistingMips, LODGroup Lightmap·Shadowmap, LQ만
// CompressionNoAlpha, 압축 끔은 !compress 또는 그림자다.
TEST(StaticLighting_ConfigureLightmapTextureFollowsUe) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterStaticLightingTypes(env.modules));
    ObjectRegistry& registry = *env.source;
    RootRef<Package> package;
    const ObjectHandle handle =
        MakeTexture(registry, HqTexturePackageId, PackageKind::Editor, package);
    REQUIRE(!handle.IsNull());
    Texture2D* texture = asset_test::Pointer<Texture2D>(registry, handle);
    REQUIRE(texture != nullptr);

    struct Expected {
        LightmapTextureKind kind;
        bool compress;
        TextureGroup group;
        uint32 noAlpha;
        uint32 none;
    };

    const Expected rows[] = {
        {LightmapTextureKind::HqCoefficients, true, TextureGroup::Lightmap, 0, 0},
        {LightmapTextureKind::HqCoefficients, false, TextureGroup::Lightmap, 0, 1},
        {LightmapTextureKind::LqCoefficients, true, TextureGroup::Lightmap, 1, 0},
        {LightmapTextureKind::LqCoefficients, false, TextureGroup::Lightmap, 1, 1},
        {LightmapTextureKind::SkyOcclusion, true, TextureGroup::Lightmap, 0, 0},
        {LightmapTextureKind::SkyOcclusion, false, TextureGroup::Lightmap, 0, 1},
        {LightmapTextureKind::StaticShadow, true, TextureGroup::Shadowmap, 0, 1},
        {LightmapTextureKind::StaticShadow, false, TextureGroup::Shadowmap, 0, 1},
    };
    for (const Expected& row : rows) {
        // 앞 행의 값이 남지 않도록 반대 값으로 되돌린다.
        texture->srgb = 1;
        texture->mipGenSettings = TextureMipGenSettings::FromTextureGroup;
        texture->compressionSettings = TextureCompressionSettings::Normalmap;
        texture->lodGroup = TextureGroup::World;
        texture->compressionNoAlpha = row.noAlpha ^ 1u;
        texture->compressionNone = row.none ^ 1u;
        ConfigureLightmapTexture(*texture, row.kind, row.compress);
        CHECK(texture->srgb == 0);
        CHECK(texture->mipGenSettings == TextureMipGenSettings::LeaveExistingMips);
        CHECK(texture->compressionSettings == TextureCompressionSettings::Default);
        CHECK(texture->lodGroup == row.group);
        CHECK(texture->compressionNoAlpha == row.noAlpha);
        CHECK(texture->compressionNone == row.none);
    }
}
#endif

} // namespace rocks::test::level_lighting_data_tests_file
