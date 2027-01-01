#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelLightingTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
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
// 한 번씩 들고, 몫의 atlas 표가 자기 것만 담고, 광원과 벽돌 없는 볼륨은 주 몫에만 있고(벽돌은
// LevelVolumeCookTests), bulk byte가 레벨 패키지로 옮겨 가고, 다시 쿠킹하면 같은 byte다. 프로파일이
// 쓰지 않는 텍스처는 빠지고, 자료가 없으면 경고, 손상되었거나 저장이 낡았으면 실패다. 스트리밍하지
// 않는 레벨은 자료를 그대로 가리킨다.
namespace rocks::level_lighting_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_lighting_test;
using namespace level_streaming_test;
using cooked_level_test::CookedBulkBytes;

namespace {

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

// 한 번도 쓰지 못하는 출력이다.
class BrokenSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

// 의존 패키지는 열리지만 그 bulk를 읽지 못한다.
class BrokenBulkOpener final : public CookDependencyOpener {
public:
    explicit BrokenBulkOpener(EditorPackageSet& packages) noexcept : opener_(packages, opens_) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        return opener_.Open(id, failure);
    }

    PackageBulkSource* BulkSource(AssetId) noexcept override {
        return &source_;
    }

private:
    class Source final : public PackageBulkSource {
    public:
        Result<Span<const uint8>> ReadBulk(const BulkDataRef&) noexcept override {
            return Result<Span<const uint8>>::Failure(ErrorCode::IoError);
        }
    };

    uint64 opens_ = 0;
    EditorDependencyOpener opener_;
    Source source_;
};

// 쿠킹한 몫을 모두 모은 항목 하나다. 텍스처는 몫의 번호 대신 id로 견준다.
struct MergedEntry {
    LightBakeKey key;
    uint32 lod = 0;
    LightingAtlasTextures textures;
    Vec4 scaleBias;

    bool operator==(const MergedEntry& other) const noexcept {
        return key == other.key && lod == other.lod &&
               textures.hqCoefficients == other.textures.hqCoefficients &&
               textures.lqCoefficients == other.textures.lqCoefficients &&
               textures.skyOcclusion == other.textures.skyOcclusion &&
               textures.staticShadow == other.textures.staticShadow && scaleBias == other.scaleBias;
    }
};

bool MergePart(const LightingPart& part, Array<MergedEntry>& out) noexcept {
    for (const LightmapInstanceEntry& entry : part.instances) {
        MergedEntry merged;
        merged.key = entry.key;
        merged.lod = entry.lod;
        merged.scaleBias = entry.lightmapCoordinateScaleBias;
        if (entry.atlas != NoLightmapAtlas) {
            merged.textures = part.atlases[static_cast<usize>(entry.atlas)];
        }

        if (!out.TryPushBack(merged)) {
            return false;
        }
    }

    return true;
}

// 주 몫과 모든 셀 몫의 항목을 (key, lod) 순으로 모은다.
bool MergeParts(CookedStreamingLevel& level, Array<MergedEntry>& out) noexcept {
    LightingPart part(level.env.allocator);
    if (level.asset == nullptr || !ReadMain(level, part) || !MergePart(part, out)) {
        return false;
    }

    for (const StreamingCellRecord& cell : level.asset->streamingCells) {
        if (cell.lightingPart.IsEmpty()) {
            continue;
        }

        if (!ReadPart(level, cell.lightingPart, cell.lightingCodec, cell.lightingRawBytes, {},
                      part) ||
            !MergePart(part, out)) {
            return false;
        }
    }

    algo::Sort(out.View(), [](const MergedEntry& left, const MergedEntry& right) noexcept {
        return left.key == right.key ? left.lod < right.lod : LightBakeKeyLess(left.key, right.key);
    });
    return true;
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

    DescriptorLogs logs("has 2 lightmap textures that more than one part uses");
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

// 쿠킹에서 뺀 자료는 레벨에도 싣지 않고 알린다.
TEST(LevelLightingCook_SkipsExcludedData) {
    LitScene lit("level-lighting-cook-excluded", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    const AssetId excluded[] = {FixedId(MainId - 1), FixedId(LightingId), FixedId(UnusedId)};
    CellCookOptions options;
    options.excluded = excluded;
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, options));
    CHECK(cooked.Warnings(AssetDiagnosticCode::NeverCookReferenced) == 1);
    CHECK(EditorIsUntouched(scene));
    CookedStreamingLevel level(scene, cooked, 50);
    REQUIRE(level.asset != nullptr);
    CHECK((level.asset->lightingData.asset.IsNull() && level.asset->lightingPart.IsEmpty() &&
           level.asset->lightingTextures.IsEmpty()));
    for (const StreamingCellRecord& cell : level.asset->streamingCells) {
        CHECK((cell.lightingPart.IsEmpty() && cell.lightingTextures.IsEmpty()));
    }
}

// 주인은 종류까지 맞아야 한다. 주인이 없는 결과(따로 읽는 레벨 인스턴스)는 주 몫에 들고 지운
// 배치로 세지 않는다.
TEST(LevelLightingCook_ResolvesOwnersByKind) {
    LitScene lit("level-lighting-cook-owners", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    REQUIRE(lit.level.EditLighting([&](LevelLightingData& data, ObjectHandle) noexcept {
        for (LightmapInstanceEntry& entry : data.instances) {
            if (entry.key == FarKey) {
                // Actor의 Guid를 배치라고 적은 결과다.
                entry.ownerIsPlacement = true;
            } else if (entry.key == PlacedKey) {
                // 배치의 Guid를 Actor라고 적은 결과다.
                entry.ownerIsPlacement = false;
            } else if (entry.key == GoneKey) {
                entry.owner = Guid{};
                entry.ownerIsPlacement = false;
            }
        }

        return true;
    }));
    DescriptorLogs logs("has 1 results of placements that are no longer in the level");
    REQUIRE(logs.started);
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    CookedStreamingLevel level(scene, cooked, 60);
    REQUIRE(level.asset != nullptr);
    LightingPart part(scene.env.allocator);
    REQUIRE(ReadMain(level, part));
    REQUIRE(part.instances.Size() == 4);
    const LightBakeKey expected[] = {FarKey, MainKey, PlacedKey, GoneKey};
    for (usize index = 0; index < part.instances.Size(); ++index) {
        CHECK(part.instances[index].key == expected[index]);
    }

    CHECK(level.Cell(0, true, FarCellX, 0, 0)->lightingPart.IsEmpty());
    REQUIRE(ReadCell(level, 0, part));
    CHECK(part.instances.Size() == 3);
}

// 구운 뒤 격자가 바뀌어도 모든 결과가 한 번씩 그대로 든다.
TEST(LevelLightingCook_GridChangeKeepsEveryResult) {
    constexpr int32 WideCellSize = 20000;
    LitScene lit("level-lighting-cook-grid", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    CellCook narrow(scene.env.allocator);
    REQUIRE(CookMain(scene, narrow, {}));
    CookedStreamingLevel narrowLevel(scene, narrow, 70);
    Array<MergedEntry> before(scene.env.allocator);
    REQUIRE(MergeParts(narrowLevel, before));
    CHECK(before.Size() == 7);

    REQUIRE(scene.Settings(
        [](WorldStreamingSettings& value) noexcept { value.mainGrid.cellSize = WideCellSize; }));
    REQUIRE((scene.Save() && lit.level.PlaceRow()));
    CellCook wide(scene.env.allocator);
    REQUIRE(CookMain(scene, wide, {}));
    CookedStreamingLevel wideLevel(scene, wide, 71);
    REQUIRE(wideLevel.asset != nullptr);
    CHECK(wideLevel.Cell(0, true, FarCellX, 0, 0) == nullptr);
    Array<MergedEntry> after(scene.env.allocator);
    REQUIRE(MergeParts(wideLevel, after));
    CHECK(before == after);
}

// 몫을 만드는 중이나 패키지를 쓰는 중에 실패해도 에디터 객체는 그대로다.
TEST(LevelLightingCook_FailureRestoresEditor) {
    LitScene lit("level-lighting-cook-failure", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    BrokenSink sink;
    BrokenBulkOpener opener(scene.set);
    CellCookOptions options[2];
    options[0].sink = &sink;
    options[1].dependencies = &opener;
    for (const CellCookOptions& option : options) {
        CellCook cooked(scene.env.allocator);
        CHECK(CookMain(scene, cooked, option).Error() == ErrorCode::IoError);
        CHECK(EditorIsUntouched(scene));
    }

    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}));
}

// 옛 판의 자료와, 저장한 의존에 없는 텍스처는 쿠킹을 멈춘다. 에디터 객체는 그대로다.
TEST(LevelLightingCook_RejectsDamagedOrStaleData) {
    LitScene lit("level-lighting-cook-reject", true);
    REQUIRE(lit.ready);
    DescriptorScene& scene = lit.scene;
    REQUIRE(lit.level.EditLighting([](LevelLightingData& data, ObjectHandle) noexcept {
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
    REQUIRE(lit.level.EditLighting([&](LevelLightingData& data, ObjectHandle asset) noexcept {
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

        REQUIRE(lit.level.EditLighting([](LevelLightingData& data, ObjectHandle) noexcept {
            data.instances[0].shadowChannelMask = 1;
            return true;
        }));
        REQUIRE(lit.level.Save(LightingId));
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
