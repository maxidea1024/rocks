#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>

// 스트리밍 레벨의 조명 쿠킹 시험이다(Docs/Design/Ignis 14.17.4·14.17.8절 IG13b): 결과가 주인의 셀에
// 한 번씩 들고, 몫의 atlas 표가 자기 것만 담고, 광원과 볼륨은 주 몫에만 있고, bulk byte가 레벨
// 패키지로 옮겨 가고, 다시 쿠킹하면 같은 byte다. 프로파일이 쓰지 않는 텍스처는 빠지고, 자료가
// 없으면 경고, 손상되었거나 저장이 낡았으면 실패다. 스트리밍하지 않는 레벨은 자료를 그대로
// 가리킨다.
namespace rocks::level_lighting_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_streaming_test;
using cooked_level_test::CookedBulkBytes;

namespace {

constexpr uint64 LightingId = 5600;
constexpr StringView LightingPath = "/Game/Maps/Main_BuiltData";

// atlas 텍스처다(가까운 셀 HQ·LQ, 먼 셀 HQ·그림자, 주 몫 HQ, 어느 항목도 쓰지 않는 것).
constexpr uint64 NearHqId = 5611;
constexpr uint64 NearLqId = 5612;
constexpr uint64 FarHqId = 5613;
constexpr uint64 FarShadowId = 5614;
constexpr uint64 MainHqId = 5615;
constexpr uint64 UnusedId = 5616;
constexpr uint64 TextureIds[] = {NearHqId, NearLqId, FarHqId, FarShadowId, MainHqId, UnusedId};

// 자료의 atlas 번호다. 셀 몫에서는 0부터 다시 매긴다.
constexpr int32 UnusedAtlas = 0;
constexpr int32 FarAtlas = 1;
constexpr int32 NearAtlas = 2;
constexpr int32 MainAtlas = 3;

// key 순이 셀 순과 다르다.
constexpr LightBakeKey FarKey{1, 1};
constexpr LightBakeKey NearKey{1, 2};
constexpr LightBakeKey MainKey{1, 3};
constexpr LightBakeKey PlacedKey{1, 4};
constexpr LightBakeKey GoneKey{1, 5};
constexpr LightBakeKey BareKey{1, 6};
constexpr LightBakeKey LightKey{2, 1};
constexpr LightBakeKey SunKey{2, 2};

// 배치 행의 Guid와 같은 Actor entity는 없지만, 지운 배치의 값이다.
constexpr Guid GoneInstance{0x504c4344ull, 77};

constexpr int64 FarCellX = 5;
constexpr int64 PlacedCellX = 9;

constexpr uint32 DepthSize = 2;
constexpr uint8 DepthBytes[DepthSize * DepthSize * 2] = {1, 2, 3, 4, 5, 6, 7, 8};
constexpr int32 IndirectionExtent = 2;
constexpr uint8 IndirectionBytes[IndirectionExtent * IndirectionExtent * IndirectionExtent * 4] = {
    9, 8, 7, 6};

constexpr float NearScale = 0.25f;
constexpr float FarScale = 0.5f;

bool AppendEntry(LevelLightingData& data, const LightBakeKey& key, uint32 lod, int32 atlas,
                 const Guid& owner, bool isPlacement, float scale) noexcept {
    auto added = data.instances.TryEmplaceBack(data.instances.GetAllocator());
    if (!added) {
        return false;
    }

    LightmapInstanceEntry& entry = *added.Value();
    entry.key = key;
    entry.lod = lod;
    entry.atlas = atlas;
    entry.lightmapCoordinateScaleBias = Vec4(scale, scale, 0.125f, 0.0625f);
    entry.scaleVectors[0] = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    entry.addVectors[1] = Vec4(5.0f, 6.0f, 7.0f, 8.0f);
    entry.invUniformPenumbraSize = Vec4(1.0f, 0.5f, 0.25f, 0.125f);
    entry.owner = owner;
    entry.ownerIsPlacement = isPlacement;
    return entry.irrelevantLights.TryPushBack(SunKey).IsOk();
}

// 텍스처 하나를 atlas 칸에 건다.
bool SetSlot(DescriptorScene& scene, ObjectHandle asset, LevelLightingData& data, int32 atlas,
             ObjectRef<Texture2D> LightmapAtlas::* slot, uint64 texture) noexcept {
    const usize at = static_cast<usize>(atlas);
    return scene.set.Registry()
        .SetElementReference(scene.set.Access(), asset, data.atlases, at, data.atlases[at].*slot,
                             RepresentativeOf(scene.set, texture))
        .IsOk();
}

// 구운 스트리밍 레벨이다: 가까운 Actor(LOD 둘), 먼 Actor, 셀에 든 배치, 늘 읽는 Actor.
struct LitScene {
    LitScene(const char* name, bool isStreaming) noexcept
        : scene(name), tokens(scene.env.allocator) {
        ready = scene.ready && RegisterLevelLightingDataTypeHooks(nullptr, scene.hooks, tokens) &&
                (!isStreaming || EnableStreaming(scene)) && MakeActors() && MakeTextures() &&
                MakeLighting() && Link() && PlaceRow();
    }

    bool MakeActors() noexcept {
        const ObjectHandle nearActor = PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0));
        const ObjectHandle farActor = PointActor<Actor>(scene, Vec3d(5100.0, 100.0, 0.0));
        const ObjectHandle mainActor = scene.Spawn<Actor>();
        if (nearActor.IsNull() || farActor.IsNull() || mainActor.IsNull()) {
            return false;
        }

        nearOwner = scene.world->GetEntityId(nearActor);
        farOwner = scene.world->GetEntityId(farActor);
        mainOwner = scene.world->GetEntityId(mainActor);
        Array<InstancedStruct<>> placements(scene.env.allocator);
        InstancedStruct<> element;
        if (!element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator)) {
            return false;
        }

        element.Get<SavePlacement>()->instance = PlacedInstance;
        return placements.TryPushBack(Move(element)).IsOk() &&
               scene.world->SetLevelPlacements(scene.level, Move(placements)).IsOk() &&
               scene.Save().IsOk();
    }

    bool MakeTextures() noexcept {
        for (const uint64 id : TextureIds) {
            auto text = TryFormat(scene.env.allocator, "/Game/Maps/Atlas{}", id);
            if (!text) {
                return false;
            }

            auto path = ParseLogicalPath(scene.env.allocator, text.Value().View());
            if (!path ||
                !scene.set.Create(path.Value(), GeneratedType<Texture2D>::Id(), FixedId(id)) ||
                !Save(id)) {
                return false;
            }
        }

        return true;
    }

    bool MakeLighting() noexcept {
        auto path = ParseLogicalPath(scene.env.allocator, LightingPath);
        if (!path || !scene.set.Create(path.Value(), GeneratedType<LevelLightingData>::Id(),
                                       FixedId(LightingId))) {
            return false;
        }

        auto depth = Stage(DepthBytes);
        auto indirection = Stage(IndirectionBytes);
        if (!depth || !indirection) {
            return false;
        }

        return EditLighting([&](LevelLightingData& data, ObjectHandle asset) noexcept {
                   return Fill(data, asset, depth.Value(), indirection.Value());
               }) &&
               Save(LightingId);
    }

    bool Fill(LevelLightingData& data, ObjectHandle asset, const BulkDataRef& depth,
              const BulkDataRef& indirection) noexcept {
        for (int32 atlas = UnusedAtlas; atlas <= MainAtlas; ++atlas) {
            if (!scene.set.Registry().AddElement(scene.set.Access(), asset, data.atlases)) {
                return false;
            }
        }

        const bool textured =
            SetSlot(scene, asset, data, UnusedAtlas, &LightmapAtlas::hqCoefficients, UnusedId) &&
            SetSlot(scene, asset, data, FarAtlas, &LightmapAtlas::hqCoefficients, FarHqId) &&
            SetSlot(scene, asset, data, FarAtlas, &LightmapAtlas::staticShadow, FarShadowId) &&
            SetSlot(scene, asset, data, NearAtlas, &LightmapAtlas::hqCoefficients, NearHqId) &&
            SetSlot(scene, asset, data, NearAtlas, &LightmapAtlas::lqCoefficients, NearLqId) &&
            SetSlot(scene, asset, data, MainAtlas, &LightmapAtlas::hqCoefficients, MainHqId);
        // 배치는 먼 셀과 텍스처를 나눠 쓴다.
        const bool filled =
            textured && AppendEntry(data, FarKey, 0, FarAtlas, farOwner, false, FarScale) &&
            AppendEntry(data, NearKey, 0, NearAtlas, nearOwner, false, NearScale) &&
            AppendEntry(data, NearKey, 1, NearAtlas, nearOwner, false, NearScale) &&
            AppendEntry(data, MainKey, 0, MainAtlas, mainOwner, false, FarScale) &&
            AppendEntry(data, PlacedKey, 0, FarAtlas, PlacedInstance, true, FarScale) &&
            AppendEntry(data, GoneKey, 0, MainAtlas, GoneInstance, true, FarScale) &&
            AppendEntry(data, BareKey, 0, NoLightmapAtlas, nearOwner, false, NearScale);
        LightBakeLightEntry light;
        light.key = LightKey;
        light.shadowMapChannel = 1;
        light.depthMap.sizeX = DepthSize;
        light.depthMap.sizeY = DepthSize;
        light.depthMap.depthSamples = depth;
        LightBakeLightEntry sun;
        sun.key = SunKey;
        sun.hasStaticLighting = true;
        auto volume = data.volumes.TryEmplaceBack(data.volumes.GetAllocator());
        if (!filled || !data.lights.TryPushBack(light) || !data.lights.TryPushBack(sun) ||
            !volume) {
            return false;
        }

        VolumeLightmapData& value = volume.Value()->data;
        value.bounds = Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 100.0, 100.0));
        value.indirectionDimensions =
            IntVec3(IndirectionExtent, IndirectionExtent, IndirectionExtent);
        value.indirection.pixelFormat = static_cast<uint8>(graphics::PixelFormat::RGBA8Uint);
        value.indirection.data = indirection;
        return data.Validate().IsOk();
    }

    // 레벨이 조명 자료를 가리키게 하고 저장한다.
    bool Link() noexcept {
        LevelAsset* level = EditAsset(scene);
        return level != nullptr && level->lightingData.TryAssign(FixedId(LightingId), "").IsOk() &&
               scene.Save().IsOk();
    }

    // 펼친 Actor가 없는 배치는 자리를 모르는 행이라 자리를 준다.
    bool PlaceRow() noexcept {
        LevelAsset* level = EditAsset(scene);
        StreamingActorDescriptor* row =
            level != nullptr ? EditRow(*level, PlacedInstance) : nullptr;
        if (row == nullptr) {
            return false;
        }

        row->spatiallyLoaded = true;
        row->boundsMin = Vec3d(9100.0, 100.0, 0.0);
        row->boundsMax = Vec3d(9200.0, 200.0, 10.0);
        return true;
    }

    // 조명 자료를 fn(자료, handle)으로 고친다.
    template <class Fn>
    bool EditLighting(Fn&& fn) noexcept {
        const ObjectHandle asset = RepresentativeOf(scene.set, LightingId);
        auto borrowed =
            scene.set.Registry().ResolveForWrite<LevelLightingData>(scene.set.Access(), asset);
        if (!borrowed) {
            return false;
        }

        auto data = borrowed.Value().Get();
        return data && fn(*data.Value(), asset);
    }

    bool Save(uint64 id) noexcept {
        return scene.set.MarkDirty(FixedId(id)).IsOk() &&
               scene.set.Save(FixedId(id), scene.lock, EditorSaveOptions{}).IsOk();
    }

    Result<BulkDataRef> Stage(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(scene.env.allocator);
        if (auto copied = copy.TryAppend(bytes); !copied) {
            return Result<BulkDataRef>::Failure(copied.Error());
        }

        return scene.set.StageBulk(FixedId(LightingId), Move(copy));
    }

    DescriptorScene scene;
    Array<AssetTypeHookRegistration> tokens;
    Guid nearOwner{};
    Guid farOwner{};
    Guid mainOwner{};
    bool ready = false;
};

// 쿠킹한 몫을 읽는다. 비어 있으면 거짓이다.
bool ReadPart(CookedStreamingLevel& level, const BulkDataRef& data, WorldBodyCodec codec,
              uint64 rawBytes, Span<const BulkDataRef> bulk, LightingPart& out) noexcept {
    Array<uint8> bytes(level.env.allocator);
    return !data.IsEmpty() &&
           CookedBulkBytes(level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
                           level.cook.sidecar.Bytes(), data, codec, rawBytes, bytes,
                           level.inPackage) &&
           ReadLightingPart(bytes.View(), bulk, out).IsOk();
}

bool ReadCell(CookedStreamingLevel& level, int64 x, LightingPart& out) noexcept {
    const StreamingCellRecord* cell = level.Cell(0, true, x, 0, 0);
    return cell != nullptr && ReadPart(level, cell->lightingPart, cell->lightingCodec,
                                       cell->lightingRawBytes, {}, out);
}

bool ReadMain(CookedStreamingLevel& level, LightingPart& out) noexcept {
    const LevelAsset& asset = *level.asset;
    return ReadPart(level, asset.lightingPart, asset.lightingCodec, asset.lightingRawBytes,
                    asset.lightingBulk.View(), out);
}

bool SameTextures(const Array<SoftObjectRef<>>& textures, Span<const uint64> expected) noexcept {
    bool same = textures.Size() == expected.Size();
    for (usize index = 0; same && index < expected.Size(); ++index) {
        same = textures[index].asset == FixedId(expected[index]) &&
               textures[index].objectPath.IsEmpty();
    }

    return same;
}

// 옮긴 bulk 하나의 byte다.
bool SameBulk(CookedStreamingLevel& level, const BulkDataRef& data,
              Span<const uint8> expected) noexcept {
    Array<uint8> bytes(level.env.allocator);
    return CookedBulkBytes(level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
                           level.cook.sidecar.Bytes(), data, WorldBodyCodec::None, 0, bytes,
                           level.inPackage) &&
           SameBytes(bytes.View(), expected);
}

// 에디터 레벨 객체가 쿠킹 전 그대로인지다.
bool EditorIsUntouched(DescriptorScene& scene) noexcept {
    const LevelAsset* level = EditAsset(scene);
    return level != nullptr && level->lightingData.asset == FixedId(LightingId) &&
           level->lightingPart.IsEmpty() && level->lightingTextures.IsEmpty() &&
           level->lightingBulk.IsEmpty() && level->streamingCells.IsEmpty();
}

} // namespace

TEST(LevelLightingCook_SplitsResultsByOwner) {
    LitScene lit("level-lighting-cook", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    CellCookOptions options[3];
    options[1].codec = CookBulkCodec::Zstd;
    options[2].sidecar = false;
    uint64 serial = 10;
    for (const CellCookOptions& option : options) {
        CellCook first(scene.env.allocator);
        CellCook second(scene.env.allocator);
        REQUIRE(CookMain(scene, first, option));
        CHECK(EditorIsUntouched(scene));
        REQUIRE(CookMain(scene, second, option));
        CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
        CHECK(SameBytes(first.sidecar.Bytes(), second.sidecar.Bytes()));
        CHECK(first.warnings.IsEmpty());

        CookedStreamingLevel level(scene, first, serial++);
        REQUIRE(level.asset != nullptr);
        CHECK(level.asset->lightingData.asset.IsNull());
        CHECK(level.asset->lightingCodec ==
              (option.codec == CookBulkCodec::Zstd ? WorldBodyCodec::Zstd : WorldBodyCodec::None));

        // 가까운 셀: LOD 둘과 라이트맵 없는 항목이다.
        LightingPart part(scene.env.allocator);
        REQUIRE(ReadCell(level, 0, part));
        CHECK(level.inPackage == !option.sidecar);
        REQUIRE(part.instances.Size() == 3);
        CHECK((part.instances[0].key == NearKey && part.instances[0].lod == 0));
        CHECK((part.instances[1].key == NearKey && part.instances[1].lod == 1));
        CHECK((part.instances[2].key == BareKey && part.instances[2].atlas == NoLightmapAtlas));
        REQUIRE(part.atlases.Size() == 1);
        CHECK((part.instances[0].atlas == 0 && part.instances[1].atlas == 0));
        CHECK((part.atlases[0].hqCoefficients == FixedId(NearHqId) &&
               part.atlases[0].lqCoefficients == FixedId(NearLqId) &&
               part.atlases[0].skyOcclusion.IsNull() && part.atlases[0].staticShadow.IsNull()));
        CHECK((part.lights.IsEmpty() && part.volumes.IsEmpty()));

        // 자료의 값이 그대로 온다.
        const LightmapInstanceEntry& entry = part.instances[0];
        CHECK((entry.lightmapCoordinateScaleBias == Vec4(NearScale, NearScale, 0.125f, 0.0625f)));
        CHECK((entry.scaleVectors[0] == Vec4(1.0f, 2.0f, 3.0f, 4.0f)));
        CHECK((entry.addVectors[1] == Vec4(5.0f, 6.0f, 7.0f, 8.0f)));
        CHECK((entry.invUniformPenumbraSize == Vec4(1.0f, 0.5f, 0.25f, 0.125f)));
        CHECK((entry.irrelevantLights.Size() == 1 && entry.irrelevantLights[0] == SunKey));

        // 먼 셀과 배치의 셀은 텍스처를 나눠 쓴다.
        const uint64 farTextures[] = {FarHqId, FarShadowId};
        const struct {
            int64 x;
            LightBakeKey key;
        } shared[] = {{FarCellX, FarKey}, {PlacedCellX, PlacedKey}};
        for (const auto& row : shared) {
            REQUIRE(ReadCell(level, row.x, part));
            REQUIRE((part.instances.Size() == 1 && part.atlases.Size() == 1));
            CHECK((part.instances[0].key == row.key && part.instances[0].atlas == 0));
            CHECK((part.atlases[0].hqCoefficients == FixedId(FarHqId) &&
                   part.atlases[0].staticShadow == FixedId(FarShadowId)));
            CHECK(SameTextures(level.Cell(0, true, row.x, 0, 0)->lightingTextures, farTextures));
        }

        const uint64 nearTextures[] = {NearHqId, NearLqId};
        CHECK(SameTextures(level.Cell(0, true, 0, 0, 0)->lightingTextures, nearTextures));

        // 주 몫: 늘 읽는 Actor와 지운 배치의 항목, 광원, 볼륨이다.
        REQUIRE(ReadMain(level, part));
        REQUIRE(part.instances.Size() == 2);
        CHECK((part.instances[0].key == MainKey && part.instances[1].key == GoneKey));
        REQUIRE(part.atlases.Size() == 1);
        CHECK(part.atlases[0].hqCoefficients == FixedId(MainHqId));
        const uint64 mainTextures[] = {MainHqId};
        CHECK(SameTextures(level.asset->lightingTextures, mainTextures));
        REQUIRE((part.lights.Size() == 2 && part.volumes.Size() == 1));
        CHECK((part.lights[0].key == LightKey && part.lights[0].shadowMapChannel == 1 &&
               part.lights[0].depthMap.sizeX == DepthSize));
        CHECK((part.lights[1].key == SunKey && part.lights[1].hasStaticLighting &&
               part.lights[1].depthMap.IsEmpty()));
        CHECK(level.asset->lightingBulk.Size() == 2);
        CHECK(SameBulk(level, part.lights[0].depthMap.depthSamples, DepthBytes));
        CHECK(level.inPackage == !option.sidecar);
        CHECK(SameBulk(level, part.volumes[0].data.indirection.data, IndirectionBytes));
    }
}

// 프로파일이 쓰지 않는 역할의 텍스처는 몫에 없다. 그림자는 늘 있다.
TEST(LevelLightingCook_DropsUnusedTextureRoles) {
    LitScene lit("level-lighting-cook-roles", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    CellCookOptions options;
    options.highQualityLightmaps = false;
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, options));
    CookedStreamingLevel level(scene, cooked, 20);
    REQUIRE(level.asset != nullptr);
    LightingPart part(scene.env.allocator);
    REQUIRE(ReadCell(level, 0, part));
    REQUIRE(part.atlases.Size() == 1);
    CHECK((part.atlases[0].hqCoefficients.IsNull() &&
           part.atlases[0].lqCoefficients == FixedId(NearLqId)));
    const uint64 nearTextures[] = {NearLqId};
    CHECK(SameTextures(level.Cell(0, true, 0, 0, 0)->lightingTextures, nearTextures));
    const uint64 farTextures[] = {FarShadowId};
    CHECK(SameTextures(level.Cell(0, true, FarCellX, 0, 0)->lightingTextures, farTextures));
    // 텍스처가 모두 빠져도 항목은 남는다.
    REQUIRE(ReadMain(level, part));
    CHECK((part.instances.Size() == 2 && level.asset->lightingTextures.IsEmpty()));
}

// 지운 배치의 결과와 나눠 쓰는 텍스처를 알린다.
TEST(LevelLightingCook_ReportsStaleOwnersAndSharedTextures) {
    LitScene lit("level-lighting-cook-report", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    {
        DescriptorLogs logs("has 1 results of placements that are no longer in the level");
        REQUIRE(logs.started);
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        logs.Pump();
        CHECK(logs.counter.warnings == 1);
    }

    DescriptorLogs logs("has 2 lightmap textures that more than one cell uses");
    REQUIRE(logs.started);
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    logs.Pump();
    CHECK(logs.counter.infos == 1);
}

// 스트리밍하지 않는 레벨은 자료를 Soft로 가리키고 나누지 않는다.
TEST(LevelLightingCook_KeepsReferenceWithoutStreaming) {
    LitScene lit("level-lighting-cook-whole", false);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(EditorIsUntouched(scene));
    CookedStreamingLevel level(scene, cooked, 30);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->lightingData.asset == FixedId(LightingId));
    CHECK((level.asset->lightingPart.IsEmpty() && level.asset->lightingTextures.IsEmpty() &&
           level.asset->lightingBulk.IsEmpty()));
}

// 자료가 색인에 없으면 경고하고 조명 없이 쿠킹한다.
TEST(LevelLightingCook_WarnsOnMissingData) {
    LitScene lit("level-lighting-cook-missing", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    scene.project.files.Remove("Maps/Main_BuiltData.rasset");
    REQUIRE(scene.project.Rebuild());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(cooked.Warnings(AssetDiagnosticCode::MissingDependency) == 1);
    CHECK(EditorIsUntouched(scene));
    CookedStreamingLevel level(scene, cooked, 40);
    REQUIRE(level.asset != nullptr);
    CHECK((level.asset->lightingData.asset.IsNull() && level.asset->lightingPart.IsEmpty()));
    for (const StreamingCellRecord& cell : level.asset->streamingCells) {
        CHECK((cell.lightingPart.IsEmpty() && cell.lightingTextures.IsEmpty()));
    }
}

// 옛 판의 자료와, 저장한 의존에 없는 텍스처는 쿠킹을 멈춘다. 에디터 객체는 그대로다.
TEST(LevelLightingCook_RejectsDamagedOrStaleData) {
    LitScene lit("level-lighting-cook-reject", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    REQUIRE(lit.EditLighting([](LevelLightingData& data, ObjectHandle) noexcept {
        data.formatVersion = LevelLightingDataFormatVersion - 1;
        return true;
    }));
    {
        CellCook cooked(scene.env.allocator);
        CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::CorruptData);
        CHECK((cooked.failure.code == AssetDiagnosticCode::CorruptPackage &&
               cooked.failure.asset == FixedId(MainId) &&
               cooked.failure.related == FixedId(LightingId)));
        CHECK(EditorIsUntouched(scene));
    }

    // 저장하지 않고 텍스처를 더한다: 색인의 의존에는 없다.
    constexpr uint64 unsavedId = 5617;
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/AtlasUnsaved");
    REQUIRE(path);
    REQUIRE(scene.set.Create(path.Value(), GeneratedType<Texture2D>::Id(), FixedId(unsavedId)));
    REQUIRE(lit.EditLighting([&](LevelLightingData& data, ObjectHandle asset) noexcept {
        data.formatVersion = LevelLightingDataFormatVersion;
        return SetSlot(scene, asset, data, NearAtlas, &LightmapAtlas::skyOcclusion, unsavedId);
    }));
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::NotFound);
    CHECK((cooked.failure.code == AssetDiagnosticCode::MissingDependency &&
           cooked.failure.related == FixedId(unsavedId)));
    CHECK(EditorIsUntouched(scene));
}

// 자료를 다시 저장하거나 지우면 스트리밍 레벨의 쿠킹 키가 바뀐다. 스트리밍하지 않는 레벨의 키는
// 그대로다.
TEST(LevelLightingCook_KeyFollowsLightingData) {
    for (const bool isStreaming : {true, false}) {
        LitScene lit(isStreaming ? "level-lighting-key" : "level-lighting-key-whole", isStreaming);
        REQUIRE(lit.ready);
        DescriptorScene& scene = lit.scene;
        LevelCookProcessor processor(scene.env.allocator);
        DefaultCookProcessor fallback;
        CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
        REQUIRE(RegisterLevelCookProcessor(&processor, table));
        const auto derive = [&](ContentHash& out) noexcept {
            auto entry = scene.project.index.FindById(FixedId(MainId));
            NuggetKeyWriter writer;
            if (!entry || !processor.WriteDerivedKey(writer, *entry.Value(), scene.project.index)) {
                return false;
            }

            auto key = writer.Finish();
            if (!key) {
                return false;
            }

            out = key.Value();
            return true;
        };
        ContentHash first{};
        ContentHash same{};
        REQUIRE((derive(first) && derive(same)));
        CHECK(first == same);

        REQUIRE(lit.EditLighting([](LevelLightingData& data, ObjectHandle) noexcept {
            data.instances[0].shadowChannelMask = 1;
            return true;
        }));
        REQUIRE(lit.Save(LightingId));
        ContentHash edited{};
        REQUIRE(derive(edited));
        CHECK((edited != first) == isStreaming);

        scene.project.files.Remove("Maps/Main_BuiltData.rasset");
        REQUIRE(scene.project.Rebuild());
        ContentHash removed{};
        REQUIRE(derive(removed));
        CHECK((removed != first && removed != edited) == isStreaming);
    }
}

} // namespace rocks::level_lighting_cook_tests_file
