#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/AssetImportSceneTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakePublisher.h>
#include <Ignis/BakedVolumeParts.h>
#include <Ignis/BakedLightmapImages.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <IgnisCore/Lightmap/LightmapTexelMark.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/Lightmap/LightmapTextureKind.h>
#include <StaticLighting/StaticLightingModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureSource.h>
#include <World/World.h>

// 굽기 결과 게시 시험의 공용 장면이다(Docs/Design/Ignis 14.16.10절). Content는 메모리이고 잠금
// 파일만 디스크에 있다.
namespace rocks::bake_publish_test {

using namespace rocks::editor_set_test;
using rocks::import_scene_test::StartTicks;

constexpr uint64 MainLevelId = 0x5001;
constexpr uint64 SubLevelId = 0x5002;
constexpr uint32 MainIndex = 0;
constexpr uint32 SubIndex = 1;
constexpr Guid Placement{0x504c4143ull, 7};
constexpr StringView MainFile = "Content/Maps/Main.rasset";
constexpr StringView MainDataPath = "/Game/Maps/Main_LightingData";
constexpr StringView MainDataFile = "Content/Maps/Main_LightingData.rasset";
constexpr StringView SubDataFile = "Content/Maps/Sub_LightingData.rasset";
constexpr usize MainTextureCount = 6;
constexpr usize SubTextureCount = 2;

// 파일 시스템의 내용 전부다. 실패한 게시가 디스크를 그대로 두는지 본다.
class ContentSnapshot {
public:
    ContentSnapshot(Allocator& allocator, const MemoryFileSystem& files) noexcept
        : names_(allocator), contents_(allocator) {
        for (usize index = 0; index < files.NodeCount(); ++index) {
            String name(allocator);
            Array<uint8> bytes(allocator);
            CHECK(name.TryAssign(files.NodeName(index)));
            CHECK(bytes.TryAppend(files.Bytes(files.NodeName(index))));
            CHECK(names_.TryPushBack(Move(name)));
            CHECK(contents_.TryPushBack(Move(bytes)));
        }
    }

    bool Matches(const MemoryFileSystem& files) const noexcept {
        if (files.NodeCount() != names_.Size()) {
            return false;
        }

        for (usize index = 0; index < names_.Size(); ++index) {
            const StringView name = names_[index].View();
            if (!files.Has(name) || !SameBytes(files.Bytes(name), contents_[index].View())) {
                return false;
            }
        }

        return true;
    }

    // 찍어 둔 파일이 except만 빼고 모두 그대로인지다. prefix를 주면 그것으로 시작하는 파일만 보고,
    // 그런 파일이 하나도 없으면 거짓이다. 새 파일은 보지 않는다.
    bool IsKeptIn(const MemoryFileSystem& files, StringView except,
                  StringView prefix = {}) const noexcept {
        bool isAnySeen = false;
        for (usize index = 0; index < names_.Size(); ++index) {
            const StringView name = names_[index].View();
            if (!name.StartsWith(prefix) || name == except) {
                continue;
            }

            isAnySeen = true;
            if (!files.Has(name) || !SameBytes(files.Bytes(name), contents_[index].View())) {
                return false;
            }
        }

        return isAnySeen;
    }

private:
    Array<String> names_;
    Array<Array<uint8>> contents_;
};

// Level 둘(Main·Sub)을 저장한 프로젝트다.
struct PublishScene {
    PublishScene(AssetEnv& env, const char* tag) noexcept
        : root(tag), layout(env.allocator), files(env.allocator, Initialized(layout, root)),
          hooks(env.allocator, env.types), levelHooks(RegisterLevelAssetHooks(hooks)),
          clock(StartTicks()) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                RegisterStaticLightingTypes(env.modules).IsOk() && root.made && levelHooks &&
                !layout.Root().IsEmpty() && files.Ready() && files.AddDirectory("Content") &&
                files.AddDirectory("Config") && files.AddDirectory("Content/Maps") &&
                AddAsset<LevelAsset>(env, MainFile, MainLevelId) &&
                AddAsset<LevelAsset>(env, "Content/Maps/Sub.rasset", SubLevelId) &&
                static_cast<bool>(lock.Acquire(layout, 0));
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project) noexcept {
        return layout.Initialize(project.Root(), StringView()) ? layout.Root() : project.Root();
    }

    template <class T>
    bool AddAsset(AssetEnv& env, StringView file, uint64 id) noexcept {
        RootRef<Package> package;
        if (MakeAsset<T>(*env.source, id, package).IsNull()) {
            return false;
        }

        const Array<uint8> bytes =
            Write(env.allocator, *env.source, package.Handle(), EditorOptions());
        return !bytes.IsEmpty() && files.AddFile(file, bytes.View());
    }

    AssetServiceConfig Config(AssetEnv& env) noexcept {
        AssetServiceConfig config;
        config.packages.types = &env.types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = TestEngineVersion;
        config.packages.registryContext = ContextId{0x5055424cull, 1};
        config.packages.registryOptions.names = &env.names;
        config.clock = &clock;
        config.useCache = false;
        return config;
    }

    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    Result<AssetTypeHookRegistration> levelHooks;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    bool ready = false;
};

// 손으로 만든 굽기 결과다. version이 다르면 모든 값이 다르다.
//
// - Main: 인스턴스 0(atlas 0 — 텍스처 넷), 1(atlas 1 — 계수 둘), 2(라이트맵 없음, Level 인스턴스
//   안), 광원 0(Static), 1(Stationary, 깊이 맵)
//   인스턴스 4는 라이트맵 없이 가리기만 했다
// - 볼륨: Main은 거친 벽돌 하나와 고운 벽돌 하나, 배치와 Sub는 고운 벽돌 하나씩이다
// - Sub: 인스턴스 5는 자료에 남지 않는 것(지문 0 — ISM), 3(atlas 0 — HQ 계수와 채널 하나짜리
// 그림자), 광원 2(Static)
struct PublishBake {
    PublishBake(Allocator& allocator, uint32 version) noexcept
        : version(version), result(allocator), atlases(allocator), entries(allocator),
          depthMaps(allocator), allocator_(&allocator) {
        extracted.mainLevel = FixedId(MainLevelId);
        CHECK(extracted.publishLevels.TryPushBack(FixedId(MainLevelId)));
        CHECK(extracted.publishLevels.TryPushBack(FixedId(SubLevelId)));
        CHECK(extracted.bakedLevels.TryPushBack(FixedId(MainLevelId)));
        CHECK(extracted.bakedLevels.TryPushBack(FixedId(SubLevelId)));
        CHECK(extracted.bakedLevelInstances.TryPushBack(Placement));
        extracted.scene.settings.seed = version;
        CHECK(extracted.levelFingerprints.TryPushBack({FixedId(MainLevelId), Value(700)}));
        CHECK(extracted.levelFingerprints.TryPushBack({FixedId(SubLevelId), Value(701)}));
        extracted.bakeFingerprint = Value(750);
        result.sceneRevision.bytes[0] = static_cast<uint8>(version);
        result.checksum.bytes[0] = static_cast<uint8>(version + 1);
        result.backendVersion = 6;
        CHECK(result.denoiser.TryAssign("Test 1"));
        AddLight(FixedId(MainLevelId), BakeLightMobility::Static, NoShadowMapChannel);
        AddLight(FixedId(MainLevelId), BakeLightMobility::Stationary, 0);
        AddLight(FixedId(SubLevelId), BakeLightMobility::Static, NoShadowMapChannel);
        CHECK(atlases.TryPushBack({MainIndex, 0, {32, 16, AllLayers, MainIndex}}));
        CHECK(atlases.TryPushBack({SubIndex, 0, {16, 16, SubLayers, SubIndex}}));
        CHECK(atlases.TryPushBack({MainIndex, 1, {16, 16, ColorLayers, MainIndex}}));
        AddInstance({FixedId(MainLevelId), Guid{}}, 0, AllLayers);
        AddInstance({FixedId(MainLevelId), Guid{}}, 2, ColorLayers);
        AddInstance({FixedId(MainLevelId), Placement}, ignis::BakeNoIndex, 0);
        AddInstance({FixedId(SubLevelId), Guid{}}, 1, SubLayers);
        AddOccluder({FixedId(MainLevelId), Guid{}}, Value(900 + OccluderIndex));
        AddOccluder({FixedId(SubLevelId), Guid{}}, 0);
        ignis::BakeDepthMapUnitData map(allocator);
        map.unit.kind = ignis::BakeWorkUnitKind::ShadowDepthMap;
        map.unit.light = 1;
        map.unit.rect = {0, 0, DepthWidth, DepthHeight};
        map.worldToLight.m[12] = static_cast<double>(version);
        for (uint32 index = 0; index < DepthWidth * DepthHeight; ++index) {
            CHECK(map.depths.TryPushBack(static_cast<uint16>(index * 11 + version)));
        }

        CHECK(depthMaps.TryPushBack(Move(map)));
        AddVolume();
    }

    void AddVolume() noexcept {
        volume.bounds.min = Vec3d(-100.0, 0.0, 50.0);
        volume.bounds.max = Vec3d(1500.0, 1600.0, 1650.0);
        volume.indexCells = VolumeCells;
        volume.statistics.bricks = 4;
        for (int32 cell = 0; cell < VolumeCells.x * VolumeCells.y * VolumeCells.z; ++cell) {
            for (const uint8 value : {uint8{0}, uint8{0}, uint8{0}, uint8{4}}) {
                CHECK(volume.mainIndirection.TryPushBack(value));
            }
        }

        SetCell(IntVec3(0, 0, 0), 1, 1);
        AddPart(MainIndex, Guid{}, IntVec3(2, 1, 1), IntVec3());
        AddPart(MainIndex, Placement, IntVec3(1, 1, 1), IntVec3(3, 3, 3));
        AddPart(SubIndex, Guid{}, IntVec3(1, 1, 1), SubBrickCell);
    }

    // 주 Level의 색인 한 칸이다. 벽돌은 x축으로 한 줄에 있다.
    void SetCell(const IntVec3& cell, uint8 brick, uint8 cells) noexcept {
        const auto at =
            static_cast<usize>((cell.z * VolumeCells.y + cell.y) * VolumeCells.x + cell.x) * 4;
        volume.mainIndirection[at] = brick;
        volume.mainIndirection[at + 3] = cells;
    }

    void AddPart(uint32 level, Guid instance, const IntVec3& atlas, const IntVec3& cell) noexcept {
        const auto number = static_cast<uint32>(volume.parts.Size());
        BakedVolumePart part;
        part.level = level;
        part.levelInstance = instance;
        part.isMain = number == 0;
        part.brickCount = static_cast<uint32>(atlas.x);
        part.atlasBricks = atlas;
        CHECK((part.isMain || part.brickCells.TryPushBack(cell)));
        const usize texels = part.brickCount * 125;
        const auto fill = [&](Array<uint8>& layer, usize bytes, uint32 salt) noexcept {
            CHECK(layer.TryResize(bytes));
            for (usize index = 0; index < bytes; ++index) {
                layer[index] = static_cast<uint8>(index * 13 + number * 41 + salt * 3 + version);
            }
        };
        fill(part.ambientVector, texels * 4, 1);
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            fill(part.shCoefficients[layer], texels * 4, 2 + layer);
        }

        fill(part.skyBentNormal, texels * 4, 20);
        fill(part.directionalLightShadowing, texels, 21);
        CHECK(volume.parts.TryPushBack(Move(part)));
    }

    // Level 하나만 고른 굽기로 바꾼다. 그 뒤로 그 Level이 게시 번호 0이다.
    void KeepOnly(uint32 level) noexcept {
        const AssetId kept = extracted.publishLevels[level];
        extracted.publishLevels.Clear();
        CHECK(extracted.publishLevels.TryPushBack(kept));
        Array<BakedLightmapAtlas> keptAtlases(*allocator_);
        for (uint32 atlas = 0; atlas < atlases.Size(); ++atlas) {
            const bool isKept = atlases[atlas].level == level;
            for (BakedLightmapEntry& entry : entries) {
                if (entry.atlas == atlas) {
                    entry.atlas =
                        isKept ? static_cast<uint32>(keptAtlases.Size()) : ignis::BakeNoIndex;
                }
            }

            if (isKept) {
                BakedLightmapAtlas moved = atlases[atlas];
                moved.level = 0;
                CHECK(keptAtlases.TryPushBack(moved));
            }
        }

        atlases = Move(keptAtlases);
        Array<BakedVolumePart> keptParts(*allocator_);
        for (BakedVolumePart& part : volume.parts) {
            if (part.level == level) {
                part.level = 0;
                CHECK(keptParts.TryPushBack(Move(part)));
            }
        }

        volume.parts = Move(keptParts);
    }

    uint64 Value(uint64 base) const noexcept {
        return base + uint64{version} * 1000;
    }

    static LightBakeKey InstanceKey(uint32 index) noexcept {
        return {1, index + 1};
    }

    // 홀수 번째는 배치다.
    static BakeInstanceOwner OwnerOf(uint32 index) noexcept {
        return {Guid{3, index + 1}, index % 2 != 0};
    }

    static LightBakeKey LightKey(uint32 index) noexcept {
        return {2, index + 1};
    }

    void AddLight(AssetId level, BakeLightMobility mobility, int32 channel) noexcept {
        BakeScene& scene = extracted.scene;
        const auto index = static_cast<uint32>(scene.lights.Size());
        BakeLight light;
        light.key = LightKey(index);
        light.mobility = mobility;
        CHECK(scene.lights.TryPushBack(Move(light)));
        CHECK(scene.shadowChannels.TryPushBack(channel));
        CHECK(extracted.lightLevels.TryPushBack({level, Guid{}}));
        CHECK(extracted.lightFingerprints.TryPushBack(Value(800 + index)));
    }

    void AddInstance(const BakeTargetLevel& level, uint32 atlas, uint32 layers) noexcept {
        BakeScene& scene = extracted.scene;
        const auto index = static_cast<uint32>(scene.instances.Size());
        BakeInstance instance;
        instance.key = InstanceKey(index);
        instance.allocation = index;
        BakeAllocation allocation;
        allocation.instance = index;
        allocation.resolution = AllocationSide;
        // 라이트맵이 없는 할당은 값이 모두 무효다.
        ignis::BakeAllocationResult statistics;
        statistics.coveredTexels = CoveredTexels;
        statistics.invalidTexels = atlas == ignis::BakeNoIndex ? CoveredTexels : 0;
        CHECK(result.allocations.TryPushBack(statistics));
        CHECK(scene.instances.TryPushBack(instance));
        CHECK(scene.allocations.TryPushBack(allocation));
        CHECK(extracted.instanceLevels.TryPushBack(level));
        CHECK(extracted.instanceOwners.TryPushBack(OwnerOf(index)));
        CHECK(extracted.instanceFingerprints.TryPushBack(Value(900 + index)));
        BakedLightmapEntry entry;
        entry.atlas = atlas;
        entry.level = level.level == FixedId(MainLevelId) ? MainIndex : SubIndex;
        entry.layers = layers;
        entry.coordinateScaleBias = {0.5f, 0.25f, Number(index), 0.125f};
        entry.invUniformPenumbraSize = {Number(index + 1), 1.0f, 2.0f, 3.0f};
        for (uint32 row = 0; row < LightmapCoefficientCount; ++row) {
            entry.quantization.scaleVectors[row] = {Number(row), 1.0f, 2.0f, 3.0f};
            entry.quantization.addVectors[row] = {4.0f, Number(row), 5.0f, 6.0f};
        }

        CHECK(entry.relevantStaticLights.TryPushBack(0));
        CHECK(entry.irrelevantLights.TryPushBack(1));
        CHECK(entry.irrelevantLights.TryPushBack(2));
        CHECK(entries.TryPushBack(Move(entry)));
    }

    // 할당이 없는 인스턴스다. 지문이 0이면 항목을 게시하지 않는다.
    void AddOccluder(const BakeTargetLevel& level, uint64 fingerprint) noexcept {
        const auto index = static_cast<uint32>(extracted.scene.instances.Size());
        BakeInstance instance;
        instance.key = InstanceKey(index);
        CHECK(extracted.scene.instances.TryPushBack(instance));
        CHECK(extracted.instanceLevels.TryPushBack(level));
        CHECK(extracted.instanceOwners.TryPushBack(OwnerOf(index)));
        CHECK(extracted.instanceFingerprints.TryPushBack(fingerprint));
    }

    float Number(uint32 base) const noexcept {
        return static_cast<float>(base) + static_cast<float>(version) * 0.25f;
    }

    uint8 Texel(uint32 atlas, LightmapTextureKind kind, usize index) const noexcept {
        return static_cast<uint8>(index * 7 + atlas * 31 + static_cast<uint32>(kind) * 5 + version);
    }

    void FillTexels(uint32 atlas, LightmapTextureKind kind, Array<uint8>& out) const noexcept {
        const ignis::LightmapAtlasSize& size = atlases[atlas].size;
        const bool isColor = kind == LightmapTextureKind::HqCoefficients ||
                             kind == LightmapTextureKind::LqCoefficients;
        const uint32 height = isColor ? size.height * 2 : size.height;
        const TextureSourceFormat format = FormatOf(atlas, kind);
        uint32 mips = 1;
        for (uint32 side = size.width > height ? size.width : height; side > 1; side /= 2) {
            ++mips;
        }

        CHECK(out.TryResize(
            static_cast<usize>(TextureSourceBytes(format, size.width, height, 1, mips, false))));
        for (usize index = 0; index < out.Size(); ++index) {
            out[index] = Texel(atlas, kind, index);
        }
    }

    TextureSourceFormat FormatOf(uint32 atlas, LightmapTextureKind kind) const noexcept {
        return kind == LightmapTextureKind::StaticShadow && atlases[atlas].level == SubIndex
                   ? TextureSourceFormat::G8
                   : TextureSourceFormat::RGBA8;
    }

    BakedLightmapImages Images(uint32 atlas) const noexcept {
        BakedLightmapImages out{atlas, ignis::LightmapAtlasImages(*allocator_),
                                Array<uint8>(*allocator_)};
        const ignis::LightmapAtlasSize& size = atlases[atlas].size;
        out.images.size = size;
        CHECK(out.texelMarks.TryResize(usize{size.width} * size.height));
        for (usize index = 0; index < out.texelMarks.Size(); ++index) {
            out.texelMarks[index] = Mark(atlas, index);
        }

        if ((size.layers & ignis::BakedHighQualityLayer) != 0) {
            FillTexels(atlas, LightmapTextureKind::HqCoefficients, out.images.hqCoefficients);
        }

        if ((size.layers & ignis::BakedLowQualityLayer) != 0) {
            FillTexels(atlas, LightmapTextureKind::LqCoefficients, out.images.lqCoefficients);
        }

        if ((size.layers & ignis::BakedSkyOcclusionLayer) != 0) {
            FillTexels(atlas, LightmapTextureKind::SkyOcclusion, out.images.skyOcclusion);
        }

        if ((size.layers & ignis::BakedShadowLayers) != 0) {
            FillTexels(atlas, LightmapTextureKind::StaticShadow, out.images.staticShadow);
            out.images.shadowBytesPerTexel =
                FormatOf(atlas, LightmapTextureKind::StaticShadow) == TextureSourceFormat::G8 ? 1
                                                                                              : 4;
        }

        return out;
    }

    static uint8 Mark(uint32 atlas, usize index) noexcept {
        return static_cast<uint8>((index * 5 + atlas) % ignis::LightmapTexelMarkCount);
    }

    BakePublishDesc Desc(AssetService& service, const AssetDatabaseLock& lock) const noexcept {
        BakePublishDesc desc;
        desc.assets = &service;
        desc.lock = &lock;
        desc.extracted = &extracted;
        desc.result = &result;
        desc.atlases = atlases.View();
        desc.entries = entries.View();
        desc.depthMaps = depthMaps.View();
        desc.volume = &volume;
        return desc;
    }

    // 게시를 처음부터 끝까지 부른다. 함수 오류가 없으면 참이다(Level의 실패는 publisher에 남는다).
    bool Publish(AssetService& service, const AssetDatabaseLock& lock,
                 BakePublisher& publisher) const noexcept {
        if (!publisher.Begin(Desc(service, lock))) {
            return false;
        }

        for (uint32 atlas = 0; atlas < atlases.Size(); ++atlas) {
            if (!publisher.AddAtlas(Images(atlas))) {
                return false;
            }
        }

        for (uint32 level = 0; level < publisher.Levels().Size(); ++level) {
            if (!publisher.PublishLevel(level)) {
                return false;
            }
        }

        return true;
    }

    static constexpr uint32 ColorLayers =
        ignis::BakedHighQualityLayer | ignis::BakedLowQualityLayer;
    static constexpr uint32 AllLayers = ColorLayers | ignis::BakedSkyOcclusionLayer |
                                        ignis::BakedShadowLayer(0) | ignis::BakedShadowLayer(2);
    static constexpr uint32 SubLayers = ignis::BakedHighQualityLayer | ignis::BakedShadowLayer(0);
    static constexpr uint32 OccluderIndex = 4;
    static constexpr uint32 AllocationSide = 4;
    static constexpr uint32 CoveredTexels = 10;
    static constexpr uint32 DepthWidth = 4;
    static constexpr uint32 DepthHeight = 3;
    static constexpr IntVec3 VolumeCells{4, 8, 16};
    static constexpr IntVec3 SubBrickCell{2, 3, 5};

    uint32 version;
    BakeExtractResult extracted;
    ignis::BakeResultFile result;
    Array<BakedLightmapAtlas> atlases;
    Array<BakedLightmapEntry> entries;
    Array<ignis::BakeDepthMapUnitData> depthMaps;
    BakedVolumeParts volume;

private:
    Allocator* allocator_;
};

// 디스크에 있는 것만으로 다시 연 서비스다.
struct ReopenedProject {
    ReopenedProject(AssetEnv& env, PublishScene& scene) noexcept
        : service(env.allocator, scene.layout, scene.Config(env)),
          ready(static_cast<bool>(service.Initialize())) {
    }

    AssetService service;
    bool ready;
};

// 연 패키지의 대표 객체다. 못 열면 null이다.
template <class T>
T* OpenValue(AssetService& service, AssetId id) noexcept {
    EditorPackageSet& packages = service.Packages();
    auto package = packages.Open(id);
    if (!package) {
        return nullptr;
    }

    auto object = packages.Registry().FindChild(packages.Access(), package.Value(), "");
    return object ? Pointer<T>(packages.Registry(), object.Value()) : nullptr;
}

} // namespace rocks::bake_publish_test
