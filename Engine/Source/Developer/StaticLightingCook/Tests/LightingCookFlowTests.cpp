#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookProject.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <GraphicsTypes/PixelFormat.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLighting/Volume/VolumeLightmapData.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

// 조명 자료 쿠킹 흐름 시험이다(Docs/Design/Ignis 14.6.9절 IG1c2b): Cornell box 레벨(13.3.1절 —
// 면 일곱의 컴포넌트와 천장 rect 광원)과 그 조명 자료·atlas 텍스처 넷을 에디터 패키지로 저장하고
// CookProject로 두 프로파일(HQ·LQ를 모두 켠 Windows, HQ를 끈 Android)을 쿠킹한다. 조명 자료와
// 텍스처는 alwaysCook 디렉터리(/Game/Maps/) 밖에 두어 레벨 처리기의 Follow와 조명 자료 처리기의
// Skip만으로 대상이 정해지는지 본다. 쿠킹 결과를 AssetManager에 올려 쿠킹 참조를 읽고,
// LevelLoader로 레벨을 편입해 등록부가 같은 인스턴스·광원·볼륨을 찾고 패키지 안 bulk(깊이 맵·볼륨
// 층)를 읽는지, 조명 자료를 기다리는 동안 취소하면 편입도 lease도 남지 않는지 본다. 조명 값은 합성
// 값이다(굽기는 IG3부터 — Cornell box 장면 함수도 그때 생긴다). atlas 텍스처는 source 없는 합성
// Texture2D라 여기서는 기본 처리기(DefaultCookProcessor)가 쿠킹한다.
using namespace rocks;

namespace lighting_cook_flow_tests_file {

using namespace rocks::editor_set_test;

namespace {

// 에셋 id다(레벨, 조명 자료, atlas 텍스처 넷 — hq·lq·sky·shadow 순, HQ 텍스처를 Hard로 거는 다른
// 에셋).
constexpr uint64 LevelId = 0x7500;
constexpr uint64 LightingId = 0x7501;
constexpr usize TextureCount = 4;
constexpr uint64 TextureIds[TextureCount] = {0x7510, 0x7511, 0x7512, 0x7513};
constexpr usize HqSlot = 0;
constexpr usize LqSlot = 1;
constexpr usize SkySlot = 2;
constexpr usize ShadowSlot = 3;
constexpr uint64 PanelId = 0x7520;

constexpr StringView LevelPath = "/Game/Maps/CornellBox";
constexpr StringView LightingPath = "/Game/Lighting/CornellBox_BuiltData";
constexpr StringView TexturePaths[TextureCount] = {
    "/Game/Lighting/CornellBox_HQ", "/Game/Lighting/CornellBox_LQ", "/Game/Lighting/CornellBox_Sky",
    "/Game/Lighting/CornellBox_Shadow"};
constexpr StringView PanelPath = "/Game/Props/Panel";

constexpr StringView MapsDirectory = "/Game/Maps/";
constexpr StringView PropsDirectory = "/Game/Props/";

// Cornell box 면 수(바닥·천장·뒷벽·왼쪽 벽·오른쪽 벽·낮은 블록·높은 블록 — 13.3.1절)와 천장 rect
// 광원 크기(cm)다.
constexpr usize SurfaceCount = 7;
constexpr float CeilingLightWidth = 130.0f;
constexpr float CeilingLightHeight = 105.0f;

// 면마다 atlas 안 자리를 나누는 UV 편이와 면 하나의 UV 배율이다(합성 값).
constexpr float AtlasStep = 0.125f;
constexpr float AtlasScale = 0.25f;

// 스트리밍하는 상자의 격자다. 면마다 다른 셀에 들도록 x로 늘어놓는다(cm).
constexpr int32 StreamingCellSize = 1000;
constexpr double SurfaceSpacing = 1000.0;
constexpr double SurfaceStart = 100.0;

// 면 인스턴스가 쓰는 그림자 채널 mask다(천장 광원 하나 — 채널 0).
constexpr uint8 ShadowChannelMask = 1;

// 채움 byte의 증가 폭과 볼륨 층마다 seed를 벌리는 폭이다.
constexpr uint8 FillStride = 5;
constexpr uint8 LayerSeedStride = 9;

// 깊이 맵(2 × 2 half) byte 수다.
constexpr uint32 DepthSize = 2;
constexpr usize DepthBytes = DepthSize * DepthSize * 2;

// 볼륨 차원이다(brickSize 3에 여백 1을 더한 4³ texel 벽돌 하나). 색인 한 축은 가장 큰 벽돌이 덮는
// 칸 수(brickSize²)의 배수라, 가장 작은 볼륨은 벽돌 하나가 덮는 9³칸이다.
constexpr int32 BrickSize = 3;
constexpr int32 BrickExtent = BrickSize + 1;
constexpr int32 IndirectionExtent = BrickSize * BrickSize;
constexpr usize IndirectionTexels = 729;
constexpr usize BrickTexels = 64;

// UE 층 형식의 texel byte(ImportVolumetricLightmap.cpp:1075–1115)다.
constexpr usize FourByteTexel = 4;
constexpr usize OneByteTexel = 1;

// 볼륨 층 순서다(indirection, ambient, SH 여섯, directional 가림 — 하늘 bent normal은 빈 층).
constexpr usize AmbientLayer = 1;
constexpr usize FirstShLayer = 2;
constexpr usize ShadowingLayer = FirstShLayer + VolumeLightmapShLayerCount;
constexpr usize VolumeLayerCount = ShadowingLayer + 1;

// 레벨 요청 하나가 끝날 때까지 돌리는 진행 횟수의 상한이다(단계마다 한 번 — 시간에 기대지 않는다).
constexpr uint32 LoadRounds = 16;

// 런타임 World의 서브시스템 수(LevelLoader·LevelLightingRegistry)와 Actor 하나에서 읽는 Component
// 수의 상한이다.
constexpr usize RuntimeSubsystemCount = 2;
constexpr usize ComponentsPerActor = 8;

// 쿠킹 프로파일이다(settingsMark는 프로파일 출력 설정 해시의 입력 byte).
struct ProfileSpec {
    StringView id;
    bool highQuality = true;
    bool lowQuality = true;
    uint8 settingsMark = 0;
};

constexpr ProfileSpec DesktopProfile{"Windows", true, true, 'W'};
constexpr ProfileSpec MobileProfile{"Android", false, true, 'A'};

ContentHash HashOf(uint8 mark) noexcept {
    return ContentHasher::Hash(Span<const uint8>(&mark, 1));
}

// profile 쿠킹 루트(프로젝트 루트 기준)를 out에 쓴다.
bool AppendCookedRoot(StringBuilderBase& out, StringView profile) noexcept {
    return out.TryAppend("Saved/Cooked/").IsOk() && out.TryAppend(profile).IsOk();
}

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && (a.IsEmpty() || memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

// 결정적인 채움 byte다(seed마다 다르다).
bool Fill(Array<uint8>& out, usize bytes, uint8 seed) noexcept {
    if (!out.TryResize(bytes)) {
        return false;
    }

    for (usize index = 0; index < bytes; ++index) {
        out[index] = static_cast<uint8>(seed + index * FillStride);
    }

    return true;
}

VolumeLightmapLayer LayerOf(graphics::PixelFormat format, const BulkDataRef& data) noexcept {
    VolumeLightmapLayer layer;
    layer.pixelFormat = static_cast<uint8>(format);
    layer.data = data;
    return layer;
}

// Cornell box 레벨과 조명 자료를 저장한 에디터 프로젝트다(디스크 임시 루트 — 잠금, 그 루트의 메모리
// 파일 시스템 — Content·쿠킹 출력). withPanel이면 HQ 텍스처를 Hard로 거는 TestAsset을
// /Game/Props/에 더한다. isStreaming이면 면마다 다른 셀에 드는 스트리밍 레벨이다.
struct CornellCookProject {
    CornellCookProject(AssetEnv& sceneEnv, const char* tag, bool withPanel,
                       bool isStreaming = false) noexcept
        : env(sceneEnv), root(tag), layout(env.allocator),
          files(env.allocator, Initialized(layout, root)), index(env.allocator, layout),
          hooks(env.allocator, env.types), tokens(env.allocator), set(env.allocator, SetConfig()),
          body(env.allocator), depth(env.allocator), layers(env.allocator), panel(withPanel),
          streaming(isStreaming) {
        ready = Build();
    }

    static StringView Initialized(ProjectLayout& projectLayout, const TempProject& temp) noexcept {
        return projectLayout.Initialize(temp.Root(), StringView()) ? projectLayout.Root()
                                                                   : temp.Root();
    }

    static PackageReadOptions ReadOptions() noexcept {
        PackageReadOptions options;
        options.engineVersion = TestEngineVersion;
        return options;
    }

    EditorPackageSetConfig SetConfig() noexcept {
        EditorPackageSetConfig config;
        config.types = &env.types;
        config.files = &files;
        config.layout = &layout;
        config.index = &index;
        config.read.engineVersion = TestEngineVersion;
        config.registryContext = ContextId{0x434f524e454c4cull, 1};
        config.registryOptions.names = &env.names;
        config.hooks = &hooks;
        return config;
    }

    bool Build() noexcept {
        auto levelHooks = RegisterLevelAssetHooks(hooks);
        if (!levelHooks || !tokens.TryPushBack(Move(levelHooks.Value())) ||
            !RegisterLevelLightingDataTypeHooks(nullptr, hooks, tokens)) {
            return false;
        }

        return root.made && files.Ready() && files.AddDirectory("Content") &&
               files.AddDirectory("Content/Maps") && files.AddDirectory("Content/Lighting") &&
               files.AddDirectory("Content/Props") &&
               static_cast<bool>(index.Rebuild(files, ReadOptions())) &&
               static_cast<bool>(set.Initialize()) && static_cast<bool>(lock.Acquire(layout, 0)) &&
               AuthorLevel() && MakeTextures() && MakeLighting() && MakeLevel() &&
               (!panel || MakePanel()) && SaveAll();
    }

    // 편집 World에 Cornell box 면 일곱(SceneComponent)과 천장 rect 광원을 짓고 본문을 인코딩한다.
    // 굽기 키는 편집 World에서 만든다(단독 편입은 Entity ID가 그대로라 런타임 키와 같다).
    bool AuthorLevel() noexcept {
        WorldDesc desc;
        desc.name = "CornellAuthor";
        desc.kind = WorldKind::Editor;
        desc.context = {0x434f524e41ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& world = *made.Value();
        auto level = world.CreateLevel("CornellBox");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        if (streaming && !EnableStreaming(world, params.level)) {
            return false;
        }

        for (usize index = 0; index < SurfaceCount; ++index) {
            auto actor = world.SpawnActor<Actor>(params);
            auto component = actor ? world.AddComponent<SceneComponent>(actor.Value())
                                   : Result<ObjectHandle>::Failure(actor.Error());
            auto key = component ? MakeLightBakeKey(world, env.allocator, component.Value())
                                 : Result<LightBakeKey>::Failure(component.Error());
            if (!key) {
                return false;
            }

            surfaceKeys[index] = key.Value();
            surfaceOwners[index] = world.GetEntityId(actor.Value());
            if (streaming && !PlaceSurface(world, actor.Value(), component.Value(), index)) {
                return false;
            }
        }

        auto lightActor = world.SpawnActor<Actor>(params);
        auto light = lightActor ? world.AddComponent<RectLightComponent>(lightActor.Value())
                                : Result<ObjectHandle>::Failure(lightActor.Error());
        if (!light ||
            !world.With<RectLightComponent>(light.Value(), [](RectLightComponent& value) noexcept {
                if (auto width = value.SetSourceWidth(CeilingLightWidth); !width) {
                    return width;
                }

                return value.SetSourceHeight(CeilingLightHeight);
            })) {
            return false;
        }

        auto key = MakeLightBakeKey(world, env.allocator, light.Value());
        if (!key) {
            return false;
        }

        lightKey = key.Value();
        if (streaming) {
            // 셀 정보는 저장이 만드므로 MakeLevel까지 World를 둔다.
            author = Move(made.Value());
            authorLevel = level.Value();
            return true;
        }

        return EncodeLevelBody(env.allocator, world.Objects(), env.types, world.Access(),
                               level.Value(), LevelSaveConfig::Editor, body)
                   .IsOk() &&
               world.Shutdown().IsOk();
    }

    static bool EnableStreaming(World& world, ObjectHandle level) noexcept {
        return world
            .With<WorldSettings>(world.LevelWorldSettings(level),
                                 [](WorldSettings& value) noexcept {
                                     value.streaming.enabled = true;
                                     value.streaming.mainGrid.cellSize = StreamingCellSize;
                                 })
            .IsOk();
    }

    static bool PlaceSurface(World& world, ObjectHandle actor, ObjectHandle component,
                             usize index) noexcept {
        const Vec3d location(SurfaceStart + SurfaceSpacing * static_cast<double>(index),
                             SurfaceStart, 0.0);
        auto placed = world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location).IsOk();
        });
        auto rooted = world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(component).IsOk(); });
        return placed && placed.Value() && rooted && rooted.Value();
    }

    bool MakeTextures() noexcept {
        for (usize index = 0; index < TextureCount; ++index) {
            auto path = ParseLogicalPath(env.allocator, TexturePaths[index]);
            if (!path || !set.Create(path.Value(), GeneratedType<Texture2D>::Id(),
                                     FixedId(TextureIds[index]))) {
                return false;
            }

            textures[index] = RepresentativeOf(set, TextureIds[index]);
            if (textures[index].IsNull()) {
                return false;
            }
        }

        return true;
    }

    // bytes 사본을 조명 자료 패키지 bulk로 둔다.
    Result<BulkDataRef> Stage(const Array<uint8>& bytes) noexcept {
        Array<uint8> copy(env.allocator);
        if (auto copied = copy.TryAppend(bytes.View()); !copied) {
            return Result<BulkDataRef>::Failure(copied.Error());
        }

        return set.StageBulk(FixedId(LightingId), Move(copy));
    }

    // 색인의 모든 칸을 atlas (0, 0, 0)의 벽돌 하나로 둔다. 칸은 (벽돌 x, y, z, 덮는 칸 수)다.
    static void PointAtOnlyBrick(Array<uint8>& bytes) noexcept {
        for (usize at = 0; at < bytes.Size(); at += FourByteTexel) {
            bytes[at] = 0;
            bytes[at + 1] = 0;
            bytes[at + 2] = 0;
            bytes[at + 3] = static_cast<uint8>(IndirectionExtent);
        }
    }

    bool MakeLighting() noexcept {
        auto path = ParseLogicalPath(env.allocator, LightingPath);
        if (!path || !set.Create(path.Value(), GeneratedType<LevelLightingData>::Id(),
                                 FixedId(LightingId))) {
            return false;
        }

        const usize layerBytes[VolumeLayerCount] = {
            IndirectionTexels * FourByteTexel, BrickTexels * FourByteTexel,
            BrickTexels * FourByteTexel,       BrickTexels * FourByteTexel,
            BrickTexels * FourByteTexel,       BrickTexels * FourByteTexel,
            BrickTexels * FourByteTexel,       BrickTexels * FourByteTexel,
            BrickTexels * OneByteTexel};
        constexpr uint8 DepthSeed = 0x31;
        constexpr uint8 LayerSeed = 0x40;
        if (!Fill(depth, DepthBytes, DepthSeed)) {
            return false;
        }

        auto depthRef = Stage(depth);
        if (!depthRef) {
            return false;
        }

        depthSamples = depthRef.Value();
        for (usize index = 0; index < VolumeLayerCount; ++index) {
            Array<uint8> bytes(env.allocator);
            if (!Fill(bytes, layerBytes[index],
                      static_cast<uint8>(LayerSeed + index * LayerSeedStride))) {
                return false;
            }

            // 색인은 층 0이다. 쿠킹이 벽돌을 되찾으므로 임의 byte로 두지 않는다.
            if (index == 0) {
                PointAtOnlyBrick(bytes);
            }

            auto ref = Stage(bytes);
            if (!ref || !layers.TryPushBack(Move(bytes))) {
                return false;
            }

            layerRefs[index] = ref.Value();
        }

        return static_cast<bool>(set.WriteSaveFields(FixedId(LightingId), &WriteLighting, this));
    }

    static Result<void> WriteLighting(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle asset, void* user) noexcept {
        CornellCookProject& project = *static_cast<CornellCookProject*>(user);
        auto borrowed = registry.ResolveForWrite<LevelLightingData>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        LevelLightingData& data = *borrowed.Value().Get().Value();
        auto at = registry.AddElement(access, asset, data.atlases);
        if (!at) {
            return Result<void>::Failure(at.Error());
        }

        const usize atlas = at.Value();
        LightmapAtlas& slots = data.atlases[atlas];
        ObjectRef<Texture2D>* const refs[TextureCount] = {
            &slots.hqCoefficients, &slots.lqCoefficients, &slots.skyOcclusion, &slots.staticShadow};
        for (usize index = 0; index < TextureCount; ++index) {
            if (auto assigned = registry.SetElementReference(access, asset, data.atlases, atlas,
                                                             *refs[index], project.textures[index]);
                !assigned) {
                return assigned;
            }
        }

        // instances는 (key, lod) 오름차순이어야 한다(Validate) — 굽기 키는 해시라 면 순서와 다르다.
        usize order[SurfaceCount];
        for (usize index = 0; index < SurfaceCount; ++index) {
            usize at = index;
            while (at > 0 && LightBakeKeyLess(project.surfaceKeys[index],
                                              project.surfaceKeys[order[at - 1]])) {
                order[at] = order[at - 1];
                --at;
            }

            order[at] = index;
        }

        for (const usize surface : order) {
            auto instance = data.instances.TryEmplaceBack(data.instances.GetAllocator());
            if (!instance) {
                return Result<void>::Failure(instance.Error());
            }

            const float offset = AtlasStep * static_cast<float>(surface);
            LightmapInstanceEntry& entry = *instance.Value();
            entry.key = project.surfaceKeys[surface];
            entry.owner = project.surfaceOwners[surface];
            entry.atlas = 0;
            entry.shadowChannelMask = ShadowChannelMask;
            entry.lightmapCoordinateScaleBias = Vec4(AtlasScale, AtlasScale, offset, 0.0f);
            entry.shadowmapCoordinateScaleBias = Vec4(AtlasScale, AtlasScale, 0.0f, offset);
        }

        LightBakeLightEntry light;
        light.key = project.lightKey;
        light.shadowMapChannel = 0;
        light.hasStaticLighting = true;
        light.depthMap.sizeX = DepthSize;
        light.depthMap.sizeY = DepthSize;
        light.depthMap.depthSamples = project.depthSamples;
        if (auto pushed = data.lights.TryPushBack(light); !pushed) {
            return pushed;
        }

        auto volume = data.volumes.TryEmplaceBack(data.volumes.GetAllocator());
        if (!volume) {
            return Result<void>::Failure(volume.Error());
        }

        // Cornell box 안쪽(555 cm 상자 — 13.3.1절)을 덮는 볼륨이다.
        VolumeLightmapData& value = volume.Value()->data;
        value.bounds = Box<double>(Vec3d(0.0, -277.5, 0.0), Vec3d(555.0, 277.5, 555.0));
        value.indirectionDimensions =
            IntVec3(IndirectionExtent, IndirectionExtent, IndirectionExtent);
        value.indirection = LayerOf(graphics::PixelFormat::RGBA8Uint, project.layerRefs[0]);
        value.brickSize = BrickSize;
        value.brickDataDimensions = IntVec3(BrickExtent, BrickExtent, BrickExtent);
        value.ambientVector =
            LayerOf(graphics::PixelFormat::RG11B10Ufloat, project.layerRefs[AmbientLayer]);
        for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
            value.shCoefficients[index] =
                LayerOf(graphics::PixelFormat::BGRA8Unorm, project.layerRefs[FirstShLayer + index]);
        }

        value.directionalLightShadowing =
            LayerOf(graphics::PixelFormat::R8Unorm, project.layerRefs[ShadowingLayer]);
        return Result<void>::Success();
    }

    bool MakeLevel() noexcept {
        auto path = ParseLogicalPath(env.allocator, LevelPath);
        if (!path ||
            !NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId))) {
            return false;
        }

        if (streaming) {
            return set.WriteSaveFields(FixedId(LevelId), &LinkLighting, this).IsOk() &&
                   author->Settle().IsOk() &&
                   SaveLevel(env.allocator, set, lock, *author, authorLevel, FixedId(LevelId))
                       .IsOk() &&
                   author->Shutdown().IsOk();
        }

        Array<uint8> bytes(env.allocator);
        if (!bytes.TryAppend(body.bytes.View())) {
            return false;
        }

        auto staged = set.StageBulk(FixedId(LevelId), Move(bytes));
        if (!staged) {
            return false;
        }

        bodyRef = staged.Value();
        return static_cast<bool>(set.WriteSaveFields(FixedId(LevelId), &WriteLevel, this));
    }

    static Result<void> WriteLevel(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle asset, void* user) noexcept {
        const CornellCookProject& project = *static_cast<const CornellCookProject*>(user);
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        LevelAsset& level = *borrowed.Value().Get().Value();
        level.body = project.bodyRef;
        level.bodyTypes.Clear();
        level.bodySubobjects.Clear();
        if (auto copied = level.bodyTypes.TryAppend(project.body.description.types.View());
            !copied) {
            return copied;
        }

        if (auto copied =
                level.bodySubobjects.TryAppend(project.body.description.subobjects.View());
            !copied) {
            return copied;
        }

        level.objectCount = project.body.description.objectCount;
        level.actorCount = project.body.actorCount;
        return level.lightingData.TryAssign(FixedId(LightingId), "");
    }

    static Result<void> LinkLighting(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle asset, void*) noexcept {
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
        return borrowed
                   ? borrowed.Value().Get().Value()->lightingData.TryAssign(FixedId(LightingId), "")
                   : Result<void>::Failure(borrowed.Error());
    }

    bool MakePanel() noexcept {
        auto path = ParseLogicalPath(env.allocator, PanelPath);
        return path &&
               set.Create(path.Value(), GeneratedType<asset_fixture::TestAsset>::Id(),
                          FixedId(PanelId)) &&
               set.WriteSaveFields(FixedId(PanelId), &WritePanel, this);
    }

    static Result<void> WritePanel(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle asset, void* user) noexcept {
        const CornellCookProject& project = *static_cast<const CornellCookProject*>(user);
        auto borrowed = registry.ResolveForWrite<asset_fixture::TestAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        asset_fixture::TestAsset& value = *borrowed.Value().Get().Value();
        return registry.SetReference(access, asset, value.hard, project.textures[HqSlot]);
    }

    // 텍스처 → 조명 자료 → 레벨 → (Panel) 순으로 저장한다(저장 hook이 색인 태그를 낸다).
    bool SaveAll() noexcept {
        for (const uint64 id : TextureIds) {
            if (!set.Save(FixedId(id), lock, EditorSaveOptions{})) {
                return false;
            }
        }

        return set.Save(FixedId(LightingId), lock, EditorSaveOptions{}) &&
               set.Save(FixedId(LevelId), lock, EditorSaveOptions{}) &&
               (!panel || set.Save(FixedId(PanelId), lock, EditorSaveOptions{}));
    }

    // spec 프로파일로 쿠킹한다(alwaysCook = /Game/Maps/, Panel이 있으면 /Game/Props/도).
    Result<void> Cook(const ProfileSpec& spec, CookProjectResult& result) noexcept {
        TargetProfile profile(env.allocator);
        if (auto assigned = profile.id.TryAssign(spec.id); !assigned) {
            return assigned;
        }

        profile.highQualityLightmaps = spec.highQuality;
        profile.lowQualityLightmaps = spec.lowQuality;
        CookRootLock cookLock;
        if (auto acquired = cookLock.Acquire(env.allocator, layout.SavedDirectory(),
                                             CookRootKind::Game, spec.id, 0);
            !acquired) {
            return acquired;
        }

        LevelCookProcessor levelCook(env.allocator);
        LevelLightingDataCookProcessor lightingCook;
        DefaultCookProcessor fallback;
        CookProcessorTable processors(env.allocator, env.types, fallback);
        if (auto registered = RegisterLevelCookProcessor(&levelCook, processors); !registered) {
            return registered;
        }

        if (auto registered = RegisterLevelLightingDataCookProcessor(&lightingCook, processors);
            !registered) {
            return registered;
        }

        // 레벨의 조명 자료 Soft 참조는 레벨 처리기의 Follow만으로 따라간다(14.6.9절).
        CookSettings settings(env.allocator);
        settings.cookSoftReferences = false;
        String maps(env.allocator);
        String props(env.allocator);
        if (!maps.TryAssign(MapsDirectory) || !settings.alwaysCook.TryPushBack(Move(maps)) ||
            (panel &&
             (!props.TryAssign(PropsDirectory) || !settings.alwaysCook.TryPushBack(Move(props))))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        EngineContentSettings engineContent(env.allocator);
        constexpr uint8 CookSettingsMark = 'S';
        constexpr uint8 EngineContentMark = 'C';
        CookProjectRequest request;
        request.files = &files;
        request.layout = &layout;
        request.lock = &lock;
        request.cookLock = &cookLock;
        request.index = &index;
        request.packages = &set;
        request.types = &env.types;
        request.processors = &processors;
        request.profile = &profile;
        request.profileSettings = HashOf(spec.settingsMark);
        request.settings = &settings;
        request.cookSettings = HashOf(CookSettingsMark);
        request.engineContent = &engineContent;
        request.engineContentSettings = HashOf(EngineContentMark);
        request.cookedBy = TestEngineVersion;
        return CookProject(env.allocator, request, result);
    }

    // spec 쿠킹의 매니페스트를 읽는다.
    Result<CookedManifest> Manifest(StringView profile) noexcept {
        StringBuilder<128> path(env.allocator);
        if (!AppendCookedRoot(path, profile) || !path.TryAppend("/CookedManifest.rman")) {
            return Result<CookedManifest>::Failure(ErrorCode::OutOfMemory);
        }

        return ReadCookedManifest(env.allocator, files.Bytes(path.View()));
    }

    // 에디터 조명 자료의 atlas 칸이 처음 텍스처 그대로인지다(쿠킹이 되돌렸는지).
    bool EditorSlotsIntact() noexcept {
        bool intact = false;
        (void)WithBorrow<LevelLightingData>(
            set.Registry(), RepresentativeOf(set, LightingId),
            [&](LevelLightingData& value) noexcept {
                if (value.atlases.Size() != 1) {
                    return true;
                }

                const LightmapAtlas& slots = value.atlases[0];
                intact = slots.hqCoefficients.Handle() == textures[HqSlot] &&
                         slots.lqCoefficients.Handle() == textures[LqSlot] &&
                         slots.skyOcclusion.Handle() == textures[SkySlot] &&
                         slots.staticShadow.Handle() == textures[ShadowSlot];
                return true;
            });
        return intact;
    }

    AssetEnv& env;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetIndex index;
    AssetTypeHookTable hooks;
    // hook 등록 표다(hooks보다 먼저 사라져야 한다 — AssetTypeHookTable 계약).
    Array<AssetTypeHookRegistration> tokens;
    EditorPackageSet set;
    AssetDatabaseLock lock;
    LevelBodyEncodeResult body;
    BulkDataRef bodyRef{};
    ObjectHandle textures[TextureCount];
    LightBakeKey surfaceKeys[SurfaceCount];
    Guid surfaceOwners[SurfaceCount];
    LightBakeKey lightKey;
    // 스트리밍 레벨을 지은 World다(저장한 뒤에는 끝나 있다).
    UniquePtr<World> author;
    ObjectHandle authorLevel;
    // 에디터 깊이 맵·볼륨 층 byte와 그 bulk 참조다(쿠킹 결과 대조).
    Array<uint8> depth;
    BulkDataRef depthSamples{};
    Array<Array<uint8>> layers;
    BulkDataRef layerRefs[VolumeLayerCount];
    bool panel = false;
    bool streaming = false;
    bool ready = false;
};

// 결과 기록이다.
struct LoadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    LoadedLevel level;
};

LevelLoadCallback Record(Allocator& allocator, LoadRecord& record) noexcept {
    auto made =
        LevelLoadCallback::TryCreate(allocator, [&record](Result<LoadedLevel> loaded) noexcept {
            ++record.calls;
            record.error = loaded ? ErrorCode::None : loaded.Error();
            if (loaded) {
                record.level = Move(loaded.Value());
            }
        });
    return made ? Move(made.Value()) : LevelLoadCallback();
}

// 한 프로파일의 쿠킹 출력(매니페스트·패키지·sidecar)을 올린 AssetManager와 LevelLoader·등록부를
// 가진 World다.
struct CookedRuntime {
    explicit CookedRuntime(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), manifest(sceneEnv.allocator), root(sceneEnv.allocator),
          lightingPath(sceneEnv.allocator), streamed(sceneEnv.allocator), rig(sceneEnv) {
    }

    ~CookedRuntime() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    // project의 profile 쿠킹 출력을 IO에 올리고 AssetManager와 World를 시작한다.
    bool Start(CornellCookProject& project, StringView profile) noexcept {
        StringBuilder<128> rootPath(env.allocator);
        auto read = project.Manifest(profile);
        if (!AppendCookedRoot(rootPath, profile) || !root.TryAssign(rootPath.View()) || !read) {
            return false;
        }

        manifest = Move(read.Value());
        for (const CookedManifestEntry& entry : manifest.entries) {
            StringBuilder<256> path(env.allocator);
            if (!path.TryAppend(root.View()) || !path.TryAppendAscii('/') ||
                !AppendCookedPackagePath(path, entry.asset, entry.packageHash) ||
                !rig.io.Add(path.View(), project.files.Bytes(path.View()))) {
                return false;
            }

            if (entry.asset == FixedId(LightingId) && !lightingPath.TryAssign(path.View())) {
                return false;
            }

            if (entry.sidecarBytes == 0) {
                continue;
            }

            // 로더는 패키지를 읽을 때 sidecar 크기를 패키지 IO에서 확인하고, 스트리밍 읽기는
            // streamed로 한다 — 같은 byte를 둘 다에 둔다(ManagerRig::Cook과 같다).
            StringBuilder<256> sidecar(env.allocator);
            if (!sidecar.TryAppend(root.View()) || !sidecar.TryAppendAscii('/') ||
                !AppendCookedSidecarPath(sidecar, entry.asset, entry.sidecarHash) ||
                !rig.io.Add(sidecar.View(), project.files.Bytes(sidecar.View())) ||
                !streamed.Add(sidecar.View(), project.files.Bytes(sidecar.View()))) {
                return false;
            }
        }

        constexpr uint64 ManagerContextHigh = 0x4c494748544d47ull;
        rig.config.loader.allocator = &env.allocator;
        rig.config.loader.types = &env.types;
        rig.config.loader.manifest = &manifest;
        rig.config.loader.cookedRoot = root.View();
        rig.config.loader.runtimeProfile = profile;
        rig.config.loader.io = &rig.io;
        rig.config.loader.worker = &rig.worker;
        rig.config.registryContext = ContextId{ManagerContextHigh, 1};
        rig.config.registryOptions.names = &env.names;
        rig.config.streamedIo = &streamed;
        if (!rig.Start()) {
            return false;
        }

        subsystems[0] = LevelLoader::Type();
        subsystems[1] = LevelLightingRegistry::Type();
        WorldDesc desc;
        desc.name = "CornellRuntime";
        desc.context = {0x434f524e52ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, RuntimeSubsystemCount);
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        registry = world->GetSubsystem<LevelLightingRegistry>();
        return loader != nullptr && registry != nullptr && loader->BindManager(*rig.manager) &&
               registry->BindManager(*rig.manager).IsOk();
    }

    Result<LevelLoadTicket> Request(LoadRecord& record,
                                    const LevelLoadOptions& options = {}) noexcept {
        SoftObjectRef<LevelAsset> level(env.allocator);
        (void)level.TryAssign(FixedId(LevelId), "");
        return loader->RequestLevel(level, options, Record(env.allocator, record));
    }

    // 레벨 에셋의 셀 수다(읽지 못하면 0).
    usize CellCount() noexcept {
        AssetRequest request;
        request.id = FixedId(LevelId);
        auto lease = rig.manager->LoadBlocking(request, "LightingCookFlowTests");
        usize count = 0;
        if (lease) {
            (void)rig.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
                const LevelAsset* level =
                    asset_test::Pointer<LevelAsset>(rig.manager->Registry(), object);
                count = level != nullptr ? level->streamingCells.Size() : 0;
            });
        }

        return count;
    }

    // 에셋을 상주시키고(Pump) 로더 단계를 넘긴다.
    bool Run() noexcept {
        if (!rig.Settle()) {
            return false;
        }

        loader->Advance();
        return true;
    }

    bool RunUntilLoaded(const LoadRecord& record) noexcept {
        for (uint32 round = 0; round < LoadRounds && record.calls == 0; ++round) {
            if (!Run()) {
                return false;
            }
        }

        return record.calls != 0;
    }

    // 쌓인 패키지 읽기 가운데 조명 자료가 아닌 것을 모두 내보낸다.
    void CompleteAllButLighting() noexcept {
        for (usize index = 0; index < rig.io.held.Size();) {
            const asset_test::TestPackageIo::Held& held = rig.io.held[index];
            if (StringView(held.read->path, held.read->pathBytes) == lightingPath.View()) {
                ++index;
                continue;
            }

            asset_test::TestPackageIo::Held entry = held;
            (void)rig.io.held.TryRemoveAt(index);
            entry.read->complete(*entry.read, entry.result);
        }
    }

    // 조명 자료 읽기 하나만 쌓여 있는지다.
    bool OnlyLightingHeld() const noexcept {
        return rig.io.held.Size() == 1 &&
               StringView(rig.io.held[0].read->path, rig.io.held[0].read->pathBytes) ==
                   lightingPath.View();
    }

    // 조명 자료 asset을 상주시킨다.
    Result<AssetLease> LoadLighting() noexcept {
        AssetRequest request;
        request.id = FixedId(LightingId);
        return rig.manager->LoadBlocking(request, "LightingCookFlowTests");
    }

    // World의 Level 수다(persistent 포함).
    usize LevelCount() noexcept {
        usize count = 0;
        world->ForEachLevel([&](ObjectHandle) noexcept { ++count; });
        return count;
    }

    AssetEnv& env;
    CookedManifest manifest;
    String root;
    String lightingPath;
    // AssetManager보다 오래 산다(AssetManagerConfig::streamedIo 계약 — rig보다 먼저 선언).
    asset_test::GateStreamedIo streamed;
    asset_test::ManagerRig rig;
    WorldSubsystemType subsystems[RuntimeSubsystemCount];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    LevelLightingRegistry* registry = nullptr;
};

bool RegisterFlowTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterLevelAssetsTypes(env.modules).IsOk() &&
           RegisterStaticLightingTypes(env.modules).IsOk() &&
           static_cast<bool>(generated::AssetCooker::RegisterModuleTypes(env.modules));
}

const CookedManifestEntry* EntryOf(const CookedManifest& manifest, uint64 id) noexcept {
    for (const CookedManifestEntry& entry : manifest.entries) {
        if (entry.asset == FixedId(id)) {
            return &entry;
        }
    }

    return nullptr;
}

bool DependsOn(const CookedManifestEntry& entry, uint64 id,
               PackageDependencyKind kind = PackageDependencyKind::Hard) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.asset == FixedId(id) && dependency.kind == kind) {
            return true;
        }
    }

    return false;
}

// 쿠킹 조명 자료 atlas 칸의 null 여부다(hq·lq·sky·shadow 순 — 칸이 있으면 참).
struct CookedSlots {
    bool read = false;
    bool present[TextureCount] = {};
};

CookedSlots ReadCookedSlots(CookedRuntime& runtime, const AssetLease& lease) noexcept {
    CookedSlots slots;
    AssetManager& manager = *runtime.rig.manager;
    (void)manager.With(lease, [&](ObjectHandle asset) noexcept {
        const LevelLightingData* data =
            asset_test::Pointer<LevelLightingData>(manager.Registry(), asset);
        if (data == nullptr || data->atlases.Size() != 1) {
            return;
        }

        const LightmapAtlas& atlas = data->atlases[0];
        slots.present[HqSlot] = !atlas.hqCoefficients.Handle().IsNull();
        slots.present[LqSlot] = !atlas.lqCoefficients.Handle().IsNull();
        slots.present[SkySlot] = !atlas.skyOcclusion.Handle().IsNull();
        slots.present[ShadowSlot] = !atlas.staticShadow.Handle().IsNull();
        slots.read = true;
    });
    return slots;
}

// lease 패키지 안 bulk byte가 expected와 같은지다(AssetManager::With 안 Package::BulkBytes).
bool SameBulk(AssetManager& manager, const AssetLease& lease, const BulkDataRef& ref,
              Span<const uint8> expected) noexcept {
    bool same = false;
    (void)manager.With(lease, [&](ObjectHandle) noexcept {
        const Package* package = asset_test::Pointer<Package>(manager.Registry(), lease.Package());
        if (package == nullptr) {
            return;
        }

        auto bytes = package->BulkBytes(ref);
        same = bytes && SameBytes(bytes.Value(), expected);
    });
    return same;
}

// 볼륨 층을 층 순서(indirection, ambient, SH 여섯, directional 가림)로 out에 둔다.
void VolumeLayersOf(const VolumeLightmapData& data,
                    const VolumeLightmapLayer* (&out)[VolumeLayerCount]) noexcept {
    out[0] = &data.indirection;
    out[AmbientLayer] = &data.ambientVector;
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        out[FirstShLayer + index] = &data.shCoefficients[index];
    }

    out[ShadowingLayer] = &data.directionalLightShadowing;
}

// 쿠킹 조명 자료(lease)의 깊이 맵과 볼륨 층 byte가 에디터 값과 같은지다(패키지 안 bulk).
bool CookedBulkMatchesEditor(CookedRuntime& runtime, const AssetLease& lease,
                             const CornellCookProject& project) noexcept {
    AssetManager& manager = *runtime.rig.manager;
    bool same = false;
    (void)manager.With(lease, [&](ObjectHandle asset) noexcept {
        const LevelLightingData* data =
            asset_test::Pointer<LevelLightingData>(manager.Registry(), asset);
        const Package* package = asset_test::Pointer<Package>(manager.Registry(), lease.Package());
        if (data == nullptr || package == nullptr || data->lights.Size() != 1 ||
            data->volumes.Size() != 1) {
            return;
        }

        auto depth = package->BulkBytes(data->lights[0].depthMap.depthSamples);
        if (!depth || !SameBytes(depth.Value(), project.depth.View())) {
            return;
        }

        const VolumeLightmapLayer* layers[VolumeLayerCount] = {};
        VolumeLayersOf(data->volumes[0].data, layers);
        for (usize index = 0; index < VolumeLayerCount; ++index) {
            auto bytes = package->BulkBytes(layers[index]->data);
            if (!bytes || !SameBytes(bytes.Value(), project.layers[index].View())) {
                return;
            }
        }

        same = true;
    });
    return same;
}

// 런타임 World의 Component를 모두 훑어 등록부가 런타임 굽기 키(MakeLightBakeKey)로 찾는 면
// 인스턴스·광원 수를 센다(편집 World에서 만든 키와 같아야 찾는다).
struct RuntimeKeyHits {
    usize instances = 0;
    usize lights = 0;
};

RuntimeKeyHits CountRuntimeKeyHits(CookedRuntime& runtime) noexcept {
    RuntimeKeyHits hits;
    World& world = *runtime.world;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        ObjectHandle components[ComponentsPerActor];
        auto count = world.GetComponents(actor, Span<ObjectHandle>(components, ComponentsPerActor));
        if (!count) {
            return;
        }

        const usize used = count.Value() < ComponentsPerActor ? count.Value() : ComponentsPerActor;
        for (usize index = 0; index < used; ++index) {
            if (runtime.registry->FindValidInstance(components[index], 0).IsFound()) {
                ++hits.instances;
            }

            if (runtime.registry->FindValidLight(components[index]).IsFound()) {
                ++hits.lights;
            }
        }
    });
    return hits;
}

} // namespace

// 두 프로파일 쿠킹: 레벨이 조명 자료를 Soft로 걸어도(cookSoftReferences 거짓) 레벨 처리기의
// Follow로 함께 쿠킹된다. HQ·LQ를 켠 프로파일은 텍스처 넷을, HQ를 끈 프로파일은 LQ·그림자만
// 매니페스트에 넣고, 조명 자료의 쿠킹 의존과 참조도 같다. 진단은 없고 쿠킹 뒤 에디터 참조는
// 그대로다.
TEST(StaticLightingCookFlow_TwoProfilesCookLevelWithLighting) {
    AssetEnv env;
    REQUIRE(RegisterFlowTypes(env));
    CornellCookProject project(env, "lighting-flow-profiles", false);
    REQUIRE(project.ready);

    CookProjectResult desktop(env.allocator);
    REQUIRE(project.Cook(DesktopProfile, desktop));
    CHECK(desktop.published);
    CHECK(desktop.diagnostics.IsEmpty());
    auto desktopManifest = project.Manifest(DesktopProfile.id);
    REQUIRE(desktopManifest);
    const CookedManifest& full = desktopManifest.Value();
    CHECK(full.entries.Size() == 2 + TextureCount);
    const CookedManifestEntry* fullLevel = EntryOf(full, LevelId);
    REQUIRE(fullLevel != nullptr);
    CHECK(DependsOn(*fullLevel, LightingId, PackageDependencyKind::Soft));
    CHECK(!DependsOn(*fullLevel, LightingId));
    const CookedManifestEntry* fullLighting = EntryOf(full, LightingId);
    REQUIRE(fullLighting != nullptr);
    for (const uint64 id : TextureIds) {
        CHECK(EntryOf(full, id) != nullptr);
        CHECK(DependsOn(*fullLighting, id));
    }

    CHECK(project.EditorSlotsIntact());

    CookProjectResult mobile(env.allocator);
    REQUIRE(project.Cook(MobileProfile, mobile));
    CHECK(mobile.published);
    CHECK(mobile.diagnostics.IsEmpty());
    auto mobileManifest = project.Manifest(MobileProfile.id);
    REQUIRE(mobileManifest);
    const CookedManifest& reduced = mobileManifest.Value();
    CHECK(reduced.entries.Size() == 4u);
    const CookedManifestEntry* reducedLevel = EntryOf(reduced, LevelId);
    REQUIRE(reducedLevel != nullptr);
    CHECK(DependsOn(*reducedLevel, LightingId, PackageDependencyKind::Soft));
    CHECK(!DependsOn(*reducedLevel, LightingId));
    const CookedManifestEntry* reducedLighting = EntryOf(reduced, LightingId);
    REQUIRE(reducedLighting != nullptr);
    CHECK(EntryOf(reduced, TextureIds[HqSlot]) == nullptr);
    CHECK(EntryOf(reduced, TextureIds[SkySlot]) == nullptr);
    CHECK(EntryOf(reduced, TextureIds[LqSlot]) != nullptr);
    CHECK(EntryOf(reduced, TextureIds[ShadowSlot]) != nullptr);
    CHECK(!DependsOn(*reducedLighting, TextureIds[HqSlot]));
    CHECK(!DependsOn(*reducedLighting, TextureIds[SkySlot]));
    CHECK(DependsOn(*reducedLighting, TextureIds[LqSlot]));
    CHECK(DependsOn(*reducedLighting, TextureIds[ShadowSlot]));
    CHECK(project.EditorSlotsIntact());

    // 쿠킹 패키지의 참조: Windows는 넷 모두, Android는 HQ 역할(hq·sky)이 null이다. 깊이 맵·볼륨
    // 층 byte는 두 프로파일 모두 에디터 값과 같다.
    const ProfileSpec* profiles[] = {&DesktopProfile, &MobileProfile};
    for (const ProfileSpec* spec : profiles) {
        CookedRuntime runtime(env);
        REQUIRE(runtime.Start(project, spec->id));
        auto lease = runtime.LoadLighting();
        REQUIRE(lease);
        const CookedSlots slots = ReadCookedSlots(runtime, lease.Value());
        REQUIRE(slots.read);
        CHECK(slots.present[HqSlot] == spec->highQuality);
        CHECK(slots.present[SkySlot] == spec->highQuality);
        CHECK(slots.present[LqSlot]);
        CHECK(slots.present[ShadowSlot]);
        CHECK(CookedBulkMatchesEditor(runtime, lease.Value(), project));
    }
}

// 다른 에셋(Panel)이 같은 HQ 텍스처를 Hard로 걸면 HQ를 끈 프로파일에도 그 텍스처가 대상이다. 조명
// 자료의 쿠킹 의존과 참조에는 그래도 없다.
TEST(StaticLightingCookFlow_SharedHqTextureStaysForOtherAsset) {
    AssetEnv env;
    REQUIRE(RegisterFlowTypes(env));
    CornellCookProject project(env, "lighting-flow-shared", true);
    REQUIRE(project.ready);
    CookProjectResult mobile(env.allocator);
    REQUIRE(project.Cook(MobileProfile, mobile));
    CHECK(mobile.published);
    CHECK(mobile.diagnostics.IsEmpty());
    auto manifest = project.Manifest(MobileProfile.id);
    REQUIRE(manifest);
    // 레벨·조명 자료·LQ·그림자에 Panel과 그것이 건 HQ가 더해진다.
    constexpr usize SharedEntryCount = 6;
    CHECK(manifest.Value().entries.Size() == SharedEntryCount);
    const CookedManifestEntry* panel = EntryOf(manifest.Value(), PanelId);
    const CookedManifestEntry* lighting = EntryOf(manifest.Value(), LightingId);
    REQUIRE(panel != nullptr);
    REQUIRE(lighting != nullptr);
    CHECK(EntryOf(manifest.Value(), TextureIds[HqSlot]) != nullptr);
    CHECK(DependsOn(*panel, TextureIds[HqSlot]));
    CHECK(!DependsOn(*lighting, TextureIds[HqSlot]));
    CHECK(EntryOf(manifest.Value(), TextureIds[SkySlot]) == nullptr);

    CookedRuntime runtime(env);
    REQUIRE(runtime.Start(project, MobileProfile.id));
    auto lease = runtime.LoadLighting();
    REQUIRE(lease);
    const CookedSlots slots = ReadCookedSlots(runtime, lease.Value());
    REQUIRE(slots.read);
    CHECK(!slots.present[HqSlot]);
    CHECK(!slots.present[SkySlot]);
    CHECK(slots.present[LqSlot]);
    CHECK(slots.present[ShadowSlot]);
}

// 셀이 있는 맵을 주 Level로 열 수 있게 달기만 하는 정책이다. 셀은 시험이 직접 올린다.
class IdleFlowDriver final : public LevelStreamingDriver {
public:
    void BeforeAdvance(World&, const TickContext&) noexcept override {
    }

    void AfterAdvance(World&, const TickContext&) noexcept override {
    }
};

// 스트리밍 레벨: 조명 자료 패키지는 쿠킹 결과에 없고 텍스처는 있다. 주 Level과 셀을 읽으면 면마다
// 자기 셀의 몫에서 찾아지고, 광원과 볼륨은 주 Level의 것이다. 셀을 내리면 그 면만 사라진다.
TEST(StaticLightingCookFlow_StreamingLevelLoadsLightingPerCell) {
    AssetEnv env;
    REQUIRE(RegisterFlowTypes(env));
    CornellCookProject project(env, "lighting-flow-streaming", false, true);
    REQUIRE(project.ready);
    for (const ProfileSpec* spec : {&DesktopProfile, &MobileProfile}) {
        CookProjectResult cooked(env.allocator);
        REQUIRE(project.Cook(*spec, cooked));
        CHECK((cooked.published && cooked.diagnostics.IsEmpty()));
        CHECK(project.EditorSlotsIntact());
        auto manifest = project.Manifest(spec->id);
        REQUIRE(manifest);
        CHECK(EntryOf(manifest.Value(), LightingId) == nullptr);
        CHECK(manifest.Value().entries.Size() == (spec->highQuality ? 1 + TextureCount : 3));
        const CookedManifestEntry* cookedLevel = EntryOf(manifest.Value(), LevelId);
        REQUIRE(cookedLevel != nullptr);
        CHECK(!DependsOn(*cookedLevel, LightingId, PackageDependencyKind::Soft));
        CHECK(DependsOn(*cookedLevel, TextureIds[LqSlot], PackageDependencyKind::Soft));
        CHECK(DependsOn(*cookedLevel, TextureIds[HqSlot], PackageDependencyKind::Soft) ==
              spec->highQuality);

        IdleFlowDriver driver;
        CookedRuntime runtime(env);
        REQUIRE(runtime.Start(project, spec->id));
        REQUIRE(runtime.loader->SetStreamingDriver(&driver));
        LoadRecord opened;
        LevelLoadOptions options;
        options.main = true;
        auto mainTicket = runtime.Request(opened, options);
        REQUIRE(mainTicket);
        REQUIRE((runtime.RunUntilLoaded(opened) && opened.error == ErrorCode::None));
        const ObjectHandle mainLevel = opened.level.Level();
        LevelLightingRegistry& registry = *runtime.registry;
        CHECK(registry.IsRegistered(mainLevel));
        CHECK((CountRuntimeKeyHits(runtime).instances == 0u));
        CHECK(registry.FindLight(project.lightKey).level == mainLevel);

        // 면마다 셀이 하나다.
        const usize cells = runtime.CellCount();
        REQUIRE(cells == SurfaceCount);
        LoadRecord records[SurfaceCount];
        options.main = false;
        for (usize cell = 0; cell < cells; ++cell) {
            options.streamingCell = static_cast<int32>(cell);
            auto ticket = runtime.Request(records[cell], options);
            REQUIRE(ticket);
            REQUIRE(
                (runtime.RunUntilLoaded(records[cell]) && records[cell].error == ErrorCode::None));
            CHECK(CountRuntimeKeyHits(runtime).instances == cell + 1);
        }

        for (const LightBakeKey& key : project.surfaceKeys) {
            const LightmapInstanceFound found = registry.FindInstance(key, 0);
            REQUIRE((found.IsFound() && found.atlas != nullptr));
            CHECK(found.level != mainLevel);
            CHECK(found.atlas->hqCoefficients ==
                  (spec->highQuality ? FixedId(TextureIds[HqSlot]) : AssetId{}));
            CHECK(found.atlas->lqCoefficients == FixedId(TextureIds[LqSlot]));
            CHECK(found.atlas->staticShadow == FixedId(TextureIds[ShadowSlot]));
        }

        const VolumeLightmapFound volume = registry.FindVolume(records[0].level.Level());
        CHECK((volume.IsFound() && volume.dataLevel == mainLevel && !volume.isBase));
        for (usize cell = 0; cell < cells; ++cell) {
            REQUIRE(runtime.loader->UnloadLevel(Move(records[cell].level)));
            REQUIRE(runtime.world->Settle());
            CHECK(CountRuntimeKeyHits(runtime).instances == cells - cell - 1);
        }

        CHECK(registry.Stats().registered == 1u);
        CHECK(runtime.loader->UnloadLevel(Move(opened.level)));
    }
}

// 레벨 로더 성공 경로(15.4절 리뷰 3): 쿠킹 레벨과 쿠킹 조명 자료가 모두 준비되어 편입하면
// GetLevelLightingData가 그 자료이고, 등록부가 면 일곱의 인스턴스(atlas 텍스처 id 넷)·광원·볼륨을
// 찾는다. 결과 lease로 패키지 안 깊이 맵·볼륨 층 bulk를 읽으면 에디터 byte와 같다.
TEST(StaticLightingCookFlow_LevelLoaderRegistersCookedLighting) {
    AssetEnv env;
    REQUIRE(RegisterFlowTypes(env));
    CornellCookProject project(env, "lighting-flow-loader", false);
    REQUIRE(project.ready);
    CookProjectResult desktop(env.allocator);
    REQUIRE(project.Cook(DesktopProfile, desktop));
    REQUIRE(desktop.published);

    CookedRuntime runtime(env);
    REQUIRE(runtime.Start(project, DesktopProfile.id));
    LoadRecord record;
    auto ticket = runtime.Request(record);
    REQUIRE(ticket);
    REQUIRE(runtime.RunUntilLoaded(record));
    REQUIRE(record.error == ErrorCode::None);
    const ObjectHandle level = record.level.Level();
    auto lighting = runtime.world->GetLevelLightingData(level);
    REQUIRE(lighting);
    CHECK(lighting.Value() == FixedId(LightingId));
    REQUIRE(runtime.registry->IsRegistered(level));

    // 편입된 Component에서 런타임 World로 만든 키가 등록부의 면 일곱과 광원 하나를 찾는다.
    const RuntimeKeyHits hits = CountRuntimeKeyHits(runtime);
    CHECK(hits.instances == SurfaceCount);
    CHECK(hits.lights == 1u);

    for (const LightBakeKey& key : project.surfaceKeys) {
        const LightmapInstanceFound found = runtime.registry->FindInstance(key, 0);
        REQUIRE(found.IsFound());
        REQUIRE(found.atlas != nullptr);
        CHECK(found.level == level);
        CHECK(found.atlas->hqCoefficients == FixedId(TextureIds[HqSlot]));
        CHECK(found.atlas->lqCoefficients == FixedId(TextureIds[LqSlot]));
        CHECK(found.atlas->skyOcclusion == FixedId(TextureIds[SkySlot]));
        CHECK(found.atlas->staticShadow == FixedId(TextureIds[ShadowSlot]));
    }

    AssetManager& manager = *runtime.rig.manager;
    const LightBakeLightFound light = runtime.registry->FindLight(project.lightKey);
    REQUIRE(light.IsFound() && light.lease != nullptr);
    CHECK(light.entry->depthMap.sizeX == DepthSize);
    CHECK(
        SameBulk(manager, *light.lease, light.entry->depthMap.depthSamples, project.depth.View()));

    const VolumeLightmapFound volume = runtime.registry->FindVolume(level);
    REQUIRE(volume.IsFound() && volume.lease != nullptr);
    const VolumeLightmapData& data = volume.entry->data;
    CHECK(data.brickSize == BrickSize);
    const VolumeLightmapLayer* layers[VolumeLayerCount] = {};
    VolumeLayersOf(data, layers);
    for (usize index = 0; index < VolumeLayerCount; ++index) {
        CHECK(SameBulk(manager, *volume.lease, layers[index]->data, project.layers[index].View()));
    }

    CHECK(data.skyBentNormal.IsEmpty());
    CHECK(runtime.loader->UnloadLevel(Move(record.level)));
}

// 조명 자료 읽기를 붙잡은 채(레벨 본문은 준비) 티켓을 놓으면 레벨은 편입되지 않고 callback도 없다.
// 조명 자료 읽기가 늦게 끝나도 lease·티켓이 남지 않는다.
TEST(StaticLightingCookFlow_CancelWhileWaitingForLighting) {
    AssetEnv env;
    REQUIRE(RegisterFlowTypes(env));
    CornellCookProject project(env, "lighting-flow-cancel", false);
    REQUIRE(project.ready);
    CookProjectResult desktop(env.allocator);
    REQUIRE(project.Cook(DesktopProfile, desktop));
    REQUIRE(desktop.published);

    CookedRuntime runtime(env);
    REQUIRE(runtime.Start(project, DesktopProfile.id));
    const usize levelsBefore = runtime.LevelCount();
    runtime.rig.io.hold = true;
    LoadRecord record;
    auto ticket = runtime.Request(record);
    REQUIRE(ticket);
    for (uint32 round = 0; round < LoadRounds && !runtime.OnlyLightingHeld(); ++round) {
        runtime.CompleteAllButLighting();
        runtime.rig.worker.RunAll();
        REQUIRE(runtime.rig.Pump());
        runtime.loader->Advance();
    }

    // 레벨 본문은 준비됐다(sidecar 스트리밍 읽기·적재 작업이 남지 않음) — 조명 자료만 기다린다.
    REQUIRE(runtime.OnlyLightingHeld());
    CHECK(runtime.streamed.held.IsEmpty());
    CHECK(runtime.rig.worker.pending.IsEmpty());
    CHECK(record.calls == 0u);
    CHECK(runtime.loader->Stats().live == 1u);
    ticket.Value().Release();
    CHECK(runtime.loader->Stats().cancelled == 1u);

    runtime.rig.io.hold = false;
    runtime.rig.io.Complete();
    REQUIRE(runtime.Run());
    REQUIRE(runtime.rig.Pump());
    CHECK(record.calls == 0u);
    CHECK(runtime.loader->Stats().live == 0u);
    CHECK(runtime.LevelCount() == levelsBefore);
    AssetManagerSnapshot snapshot(env.allocator);
    REQUIRE(runtime.rig.manager->Describe(snapshot));
    CHECK(snapshot.liveLeases == 0u);
    CHECK(snapshot.liveTickets == 0u);
}

} // namespace lighting_cook_flow_tests_file
