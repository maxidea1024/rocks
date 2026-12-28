#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Platform/File.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "TerrainEditorTestSupport.h"

// 진짜 레벨 세션 위에 지형 편집 서비스를 올린 시험 장면이다(Docs/Design/Terrain 5.7절). 서비스
// 시험과 편집 모드 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::service_support {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::EditorWorldServices;
using editor::EditorWorldServiceToken;
using editor::TransactionHistory;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;

// layer info 패키지 경로다(OpsGrass·OpsRock id로 만든다).
inline constexpr StringView ServiceGrassPath = "/Game/Terrain/Grass";
inline constexpr StringView ServiceRockPath = "/Game/Terrain/Rock";
// 시험 엔진 Content 아래 구멍 layer 패키지와 저장소 Engine 아래 원본이다.
inline constexpr StringView ServiceHoleContentPath = "Terrain/HoleLayer.rasset";
inline constexpr StringView ServiceHoleSourcePath = "Content/Terrain/HoleLayer.rasset";
// 이 소스에서 저장소 Engine 폴더까지 걷어 낼 경로 조각 수다(파일 이름과 Tests·TerrainEditor·
// Editor·Source).
inline constexpr uint32 ServiceLevelsBelowEngine = 5;
inline constexpr uint64 ServiceMaxEngineFileBytes = 1024u * 1024u;
// 지형 subsystem을 catalog에 올리는 소유자 이름이다.
inline constexpr StringView ServiceSubsystemOwner = "TerrainEditorTests";
inline constexpr StringView ServiceLoaderOwner = "TerrainEditorTests.Assets";
inline constexpr StringView ServiceRenderSceneOwner = "TerrainEditorTests.RenderScene";
// FinalWeightBlending 칠 layer가 하나뿐일 때 정규화한 weight다.
inline constexpr int32 ServiceNormalizedWeight = 255;
// 저장 전 처리를 확인할 때 높이를 읽는 정점이다.
inline constexpr IntVec2 ServiceSampleVertex{0, 0};
// 지형 둘을 놓는 시험의 두 번째 지형 마커다.
inline constexpr Guid ServiceOtherTerrainGuid{0x7365727669636532ull, 2};
// 충돌 소스 시험의 물리 재질 패키지(grass layer info가 참조한다)와 값이다.
inline constexpr StringView ServiceIcePath = "/Game/Physics/Ice";
inline constexpr AssetId ServiceIceId{Guid{0x6963657068797369ull, 1}};
inline constexpr float ServiceIceFriction = 0.125f;
// MakeLayerInfo가 넣는 단단함이다.
inline constexpr float ServiceLayerHardness = 0.25f;
// 구멍 검사 시험의 지형 머티리얼 패키지다.
inline constexpr StringView ServiceGroundPath = "/Game/Materials/Ground";
inline constexpr AssetId ServiceGroundId{Guid{0x67726f756e643031ull, 1}};
inline constexpr float ServiceGrassMinimumWeight = 0.5f;

// 지형 편집 시험이 쓰는 엔진 모듈과 편집기의 타입을 등록한다.
bool ServiceRegisterTerrainTypes(ModuleRegistration& modules) noexcept;

// 저장소 Engine 폴더 아래 relative 파일을 읽는다(시험 소스 위치 기준 —
// Terrain_HoleLayerEngineAsset과 같은 규칙, 1 MiB 안).
inline bool ServiceReadEngineFile(StringView relative, Allocator& allocator,
                                  Array<uint8>& out) noexcept {
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < ServiceLevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    String path(allocator);
    bool existed = false;
    return path.TryAssign(StringView(source.Data(), cut)).IsOk() &&
           path.TryAppend(relative).IsOk() &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ServiceMaxEngineFileBytes,
                         out, existed)
               .IsOk() &&
           existed;
}

// 지형 색인(TerrainWorldSubsystem)을 올린 World subsystem catalog다(소멸 때 offer를 뗀다).
struct ServiceCatalog {
    explicit ServiceCatalog(Allocator& allocator) noexcept : catalog(allocator) {
        auto added =
            catalog.Add(ServiceSubsystemOwner, Span<const WorldSubsystemType>(&terrainType, 1));
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    // World의 에셋 읽기(ComponentAssetLoader)도 올린다. World를 열기 전에 부른다.
    bool AddAssetLoader() noexcept {
        auto added =
            catalog.Add(ServiceLoaderOwner, Span<const WorldSubsystemType>(&loaderType, 1));
        if (added) {
            loaderToken = added.Value();
        }

        return added.IsOk();
    }

    // World의 렌더 장면(RenderSceneSubsystem)도 올린다. 연결은 없다. World를 열기 전에 부른다.
    bool AddRenderScene() noexcept {
        auto added =
            catalog.Add(ServiceRenderSceneOwner, Span<const WorldSubsystemType>(&sceneType, 1));
        if (added) {
            sceneToken = added.Value();
        }

        return added.IsOk();
    }

    ~ServiceCatalog() {
        if (sceneToken) {
            catalog.Remove(*sceneToken);
        }

        if (loaderToken) {
            catalog.Remove(*loaderToken);
        }

        if (ready) {
            catalog.Remove(token);
        }
    }

    // catalog는 목록을 복사하지 않는다. 그래서 떼기 전까지 여기에 둔다.
    WorldSubsystemType terrainType = TerrainWorldSubsystem::Type();
    WorldSubsystemType loaderType = ComponentAssetLoader::Type();
    WorldSubsystemType sceneType = RenderSceneSubsystem::Type();
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    Optional<SubsystemCatalogToken> loaderToken;
    Optional<SubsystemCatalogToken> sceneToken;
    bool ready = false;
};

// 서비스 목록을 단 레벨 세션 장면이다: 지형 타입과 지형 색인 catalog, 지형 병합 서비스 객체.
// 소멸: 등록 토큰(열린 World의 처리기를 뗀다) → 서비스 객체 → 레벨 세션 → catalog → 목록 →
// 로그 체계 → 로그 수.
struct ServiceTerrainScene {
    explicit ServiceTerrainScene(AssetEnv& env) noexcept
        : names(env.names), services(env.allocator), catalog(env.allocator), level(env),
          service(services) {
        level.extraTypes = &ServiceRegisterTerrainTypes;
        logsReady = logs.logs.AddSink(counter).IsOk();
    }

    // withHole이면 저장소의 구멍 layer 패키지를 시험 엔진 Content에 복사한 뒤 연다.
    // settings는 World의 설정 문맥이다(렌더 장면을 붙이는 시험).
    bool Start(AssetEnv& env, bool withHole, config::ConfigContext* settings = nullptr) noexcept {
        if (!logsReady || !catalog.ready) {
            return false;
        }

        if (withHole) {
            Array<uint8> bytes(env.allocator);
            if (!ServiceReadEngineFile(ServiceHoleSourcePath, env.allocator, bytes) ||
                !asset_database_test::WriteContentFile(env.allocator, level.base.engine,
                                                       ServiceHoleContentPath, bytes.View())) {
                return false;
            }
        }

        return level.Start(env, &catalog.catalog, settings, {}, {}, nullptr, &services);
    }

    // 서비스 객체를 목록에 등록해 token에 쥔다.
    bool Register() noexcept {
        auto registered = service.Register(ModuleLease{});
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        return true;
    }

    // text에 method 섞기 방식의 layer info 패키지를 만들어 저장한다(열린 채 남는다).
    bool MakeLayerInfo(StringView text, const AssetId& id,
                       TerrainLayerBlendMethod method) noexcept {
        EditorPackageSet& set = Packages();
        auto path = ParseLogicalPath(level.allocator, text);
        auto scope = level.base.session.BeginWrite();
        if (!path || !scope ||
            !set.Create(path.Value(), GeneratedType<TerrainLayerInfo>::Id(), id)) {
            return false;
        }

        auto asset = Representative(id);
        if (!asset) {
            return false;
        }

        auto writable =
            set.Registry().ResolveForWrite<TerrainLayerInfo>(set.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto info = writable.Value().Get();
        if (!info) {
            return false;
        }

        info.Value()->blendMethod = method;
        info.Value()->hardness = ServiceLayerHardness;
        return static_cast<bool>(set.Save(id, scope.Value().Lock(), EditorSaveOptions{}));
    }

    // text에 friction인 물리 재질 패키지를 만들어 저장한다(열린 채 남는다).
    bool MakePhysicalMaterial(StringView text, const AssetId& id, float friction) noexcept {
        EditorPackageSet& set = Packages();
        auto path = ParseLogicalPath(level.allocator, text);
        auto scope = level.base.session.BeginWrite();
        if (!path || !scope ||
            !set.Create(path.Value(), GeneratedType<PhysicalMaterial>::Id(), id)) {
            return false;
        }

        auto asset = Representative(id);
        if (!asset) {
            return false;
        }

        auto writable =
            set.Registry().ResolveForWrite<PhysicalMaterial>(set.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto material = writable.Value().Get();
        if (!material) {
            return false;
        }

        material.Value()->friction = friction;
        return static_cast<bool>(set.Save(id, scope.Value().Lock(), EditorSaveOptions{}));
    }

    // text에 sockets가 있는 메시 패키지를 만든다(저장하지 않고 열린 채 남는다).
    bool MakeSocketMesh(StringView text, const AssetId& id,
                        Span<const TerrainSplineSocket> sockets) noexcept {
        EditorPackageSet& set = Packages();
        auto path = ParseLogicalPath(level.allocator, text);
        auto scope = level.base.session.BeginWrite();
        if (!path || !scope || !set.Create(path.Value(), GeneratedType<StaticMesh>::Id(), id)) {
            return false;
        }

        auto asset = Representative(id);
        if (!asset) {
            return false;
        }

        auto writable = set.Registry().ResolveForWrite<StaticMesh>(set.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto mesh = writable.Value().Get();
        for (const TerrainSplineSocket& socket : sockets) {
            MeshSocket made(level.allocator);
            made.name = socket.name;
            made.relativeLocation = socket.location;
            made.relativeRotation = socket.rotation;
            if (!mesh || !mesh.Value()->sockets.TryPushBack(Move(made))) {
                return false;
            }
        }

        return mesh.IsOk();
    }

    // text에 텍스처 패키지를 만들어 저장한다(열린 채 남는다). 정하지 않으면 회색(G8, 선형)이다.
    // values는 행 우선 texel의 byte다.
    bool MakeTexture(StringView text, const AssetId& id, IntVec2 size, Span<const uint8> values,
                     TextureSourceFormat format = TextureSourceFormat::G8,
                     bool isSrgb = false) noexcept {
        auto path = ParseLogicalPath(level.allocator, text);
        {
            auto scope = level.base.session.BeginWrite();
            if (!path || !scope ||
                !Packages().Create(path.Value(), GeneratedType<Texture2D>::Id(), id)) {
                return false;
            }
        }

        return WriteTexture(id, size, values, format, isSrgb);
    }

    // 열린 텍스처의 원본을 바꿔 저장한다(다시 가져온 것과 같다). 바뀜은 알리지 않는다.
    bool WriteTexture(const AssetId& id, IntVec2 size, Span<const uint8> values,
                      TextureSourceFormat format = TextureSourceFormat::G8,
                      bool isSrgb = false) noexcept {
        EditorPackageSet& set = Packages();
        Array<uint8> bytes(level.allocator);
        auto scope = level.base.session.BeginWrite();
        auto asset = Representative(id);
        if (!scope || !asset || !bytes.TryAppend(values)) {
            return false;
        }

        auto bulk = set.StageBulk(id, Move(bytes));
        auto writable = set.Registry().ResolveForWrite<Texture2D>(set.Access(), asset.Value());
        if (!bulk || !writable) {
            return false;
        }

        auto texture = writable.Value().Get();
        if (!texture) {
            return false;
        }

        texture.Value()->srgb = isSrgb ? 1 : 0;
        TextureSource& source = texture.Value()->source;
        source.format = format;
        source.sizeX = static_cast<uint32>(size.x);
        source.sizeY = static_cast<uint32>(size.y);
        source.numSlices = 1;
        source.bulk = bulk.Value();
        return static_cast<bool>(set.Save(id, scope.Value().Lock(), EditorSaveOptions{}));
    }

    // 열린 layer info의 spline 감쇠 변조를 바꿔 저장한다. texture는 열린 패키지고 null이면 변조가
    // 없다. 바뀜은 알리지 않는다.
    bool SetSplineModulation(
        const AssetId& layerInfo, const AssetId& texture,
        TerrainSplineModulationColorMask channel = TerrainSplineModulationColorMask::Red) noexcept {
        EditorPackageSet& set = Packages();
        auto scope = level.base.session.BeginWrite();
        auto asset = Representative(layerInfo);
        ObjectHandle target;
        if (!texture.IsNull()) {
            auto found = Representative(texture);
            if (!found) {
                return false;
            }

            target = found.Value();
        }

        if (!scope || !asset) {
            return false;
        }

        auto writable =
            set.Registry().ResolveForWrite<TerrainLayerInfo>(set.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto info = writable.Value().Get();
        if (!info) {
            return false;
        }

        info.Value()->splineFalloffModulationColorMask = channel;
        if (!set.Registry().SetReference(set.Access(), asset.Value(),
                                         info.Value()->splineFalloffModulationTexture, target)) {
            return false;
        }

        return static_cast<bool>(set.Save(layerInfo, scope.Value().Lock(), EditorSaveOptions{}));
    }

    // 열린 layer info의 충돌 값(최소 weight·물리 재질 참조 — material은 열린 패키지)을 바꿔
    // 저장한다.
    bool SetLayerCollision(const AssetId& layerInfo, float minimum,
                           const AssetId& material) noexcept {
        EditorPackageSet& set = Packages();
        auto scope = level.base.session.BeginWrite();
        auto asset = Representative(layerInfo);
        auto target = Representative(material);
        if (!scope || !asset || !target) {
            return false;
        }

        auto writable =
            set.Registry().ResolveForWrite<TerrainLayerInfo>(set.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto info = writable.Value().Get();
        if (!info) {
            return false;
        }

        info.Value()->minimumCollisionRelevanceWeight = minimum;
        if (!set.Registry().SetReference(set.Access(), asset.Value(),
                                         info.Value()->physicalMaterial, target.Value())) {
            return false;
        }

        return static_cast<bool>(set.Save(layerInfo, scope.Value().Lock(), EditorSaveOptions{}));
    }

    // 열린 id 패키지의 대표 에셋이다.
    Result<ObjectHandle> Representative(const AssetId& id) noexcept {
        EditorPackageSet& set = Packages();
        const EditorPackageInfo* info = set.Find(id);
        if (info == nullptr) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return set.Registry().FindChild(set.Access(), info->package, StringView());
    }

    // 열린 id layer info의 섞기 값이다(소스와 비교할 기대값).
    bool ExpectedBlend(const AssetId& id, TerrainPaintLayerBlend& out) noexcept {
        EditorPackageSet& set = Packages();
        auto asset = Representative(id);
        if (!asset) {
            return false;
        }

        auto info = set.Registry().Resolve<TerrainLayerInfo>(set.Access(), asset.Value());
        if (!info) {
            return false;
        }

        auto pointer = info.Value().Get();
        return pointer && pointer.Value()->MakePaintLayerBlend(out).IsOk();
    }

    bool OpenLevel() noexcept {
        return static_cast<bool>(level.levels->Open(FixedId(MainLevelId)));
    }

    // 열린 레벨에 지형을 놓는다(주인 targetLayers: Grass → OpsGrass, Rock → OpsRock — 레벨
    // 패키지에 들어 저장된다).
    Result<void> SpawnTerrain(bool painted) noexcept {
        const OpsTargetLayer targets[] = {{.name = "Grass", .layerInfo = OpsGrass},
                                          {.name = "Rock", .layerInfo = OpsRock}};
        return OpsSpawnTerrain(GetWorld(), names, OpsLayerCount, painted,
                               Span<const OpsTargetLayer>(targets), spawned, OpsTerrainGuid(),
                               level.levels->Level());
    }

    // 열린 레벨에 지형의 region을 놓는다(등록 맞추기가 재저장 목록에 넣는다 — painted는 주인과
    // 같게 줘야 경계가 맞는다).
    Result<void> SpawnRegion(ObjectHandle& region, ObjectHandle& component,
                             bool painted = false) noexcept {
        return OpsSpawnRegion(GetWorld(), OpsLayerCount, painted, region, component,
                              level.levels->Level());
    }

    EditorPackageSet& Packages() noexcept {
        return level.base.session.Packages();
    }

    World& GetWorld() noexcept {
        return *level.levels->GetWorld();
    }

    TransactionHistory& History() noexcept {
        return level.levels->Document()->History();
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *GetWorld().GetSubsystem<TerrainWorldSubsystem>();
    }

    // 지형의 재저장 목록 크기다(지형이 없으면 시험 실패와 0).
    usize ModifiedProxies() noexcept {
        const TerrainInfo* info = Subsystem().FindInfo(OpsTerrainGuid());
        CHECK(info != nullptr);
        return info == nullptr ? 0 : info->ModifiedProxyCount();
    }

    // 열린 레벨 패키지가 dirty인지다.
    bool LevelDirty() noexcept {
        const EditorPackageInfo* info = level.Info(MainLevelId);
        CHECK(info != nullptr);
        return info != nullptr && info->dirty;
    }

    uint64 Revision() noexcept {
        return level.levels->Document()->Revision();
    }

    bool HasMerge() noexcept {
        return Subsystem().HasMergeRequests(OpsTerrainGuid());
    }

    uint32 EditorWarnings() noexcept {
        (void)logs.logs.Pump();
        return counter.editorWarnings;
    }

    uint32 EditorErrors() noexcept {
        (void)logs.logs.Pump();
        return counter.editorErrors;
    }

    uint32 BackendWarnings() noexcept {
        (void)logs.logs.Pump();
        return counter.backendWarnings;
    }

    NamePool& names;
    EditorLogCounter counter;
    TerrainTestLogs logs;
    bool logsReady = false;
    EditorWorldServices services;
    ServiceCatalog catalog;
    LevelScene level;
    TerrainEditorWorldService service;
    EditorWorldServiceToken token;
    OpsSpawned spawned;
};

} // namespace rocks::test::terrain_editor::service_support

#endif // ROCKS_WITH_EDITOR_DATA
