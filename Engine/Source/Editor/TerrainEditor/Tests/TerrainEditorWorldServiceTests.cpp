// 지형 병합 편집 World 서비스 시험이다(Docs/Design/Terrain 5.7절 TN2d4c3 — 에디터 데이터 빌드):
// 에디터 칠 layer 소스(열린 패키지의 대표 에셋 값·닫힌 패키지 다시 열기·없는 id·layer info가 아닌
// 에셋·World 없음·/Engine 구멍 layer), 서비스 수명(레벨 열기·닫기·같은 객체 두 번 등록·토큰 놓기·
// 늦은 등록), tick이 관찰자 예약을 처리, packagesChanged가 그 layer info를 쓰는 지형만 weight
// 병합을 예약, 에셋 편집 기록부로 layer info 섞기 방식을 바꾸면 알림 → tick 병합이 새 값을 읽음.
// 저장 쪽(TN2d5): 저장 전 처리가 남은 예약을 기록 없이 처리, 실패해도 저장, 재저장 목록을 시작·
// Transaction 끝에 dirty로 두고 비움, 추적기가 없으면 목록 그대로. 저장·불러오기(TN2e): 다시 열기
// byte 일치, 열기 검사가 어긋난 겹친 정점을 맞추고 다시 병합, 빠진 bulk 행은 그 지형만 건너뜀.
// 충돌 소스(TN3c1): layer info 최소 weight·물리 재질 id, 물리 재질 값, 닫힌 패키지 다시 열기, 오류.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldAssetNotices.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Platform/File.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorCollisionSource.h>
#include <TerrainEditor/TerrainEditorHoleCheck.h>
#include <TerrainEditor/TerrainEditorHoleMaterials.h>
#include <TerrainEditor/TerrainEditorLayerColors.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerClearTargets.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <World/EntityRef.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>

#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"
#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::world_service_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::EditorLevelSession;
using editor::EditorWorldAssetNotices;
using editor::EditorWorldServices;
using editor::EditorWorldServiceToken;
using editor::TransactionHistory;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::PlainAssetId;
using editor_level_session_test::PlainAssetPath;

namespace {

// layer info 패키지 경로다(OpsGrass·OpsRock id로 만든다).
constexpr StringView ServiceGrassPath = "/Game/Terrain/Grass";
constexpr StringView ServiceRockPath = "/Game/Terrain/Rock";
// 시험 엔진 Content 아래 구멍 layer 패키지와 저장소 Engine 아래 원본이다.
constexpr StringView ServiceHoleContentPath = "Terrain/HoleLayer.rasset";
constexpr StringView ServiceHoleSourcePath = "Content/Terrain/HoleLayer.rasset";
// 이 소스에서 저장소 Engine 폴더까지 걷어 낼 경로 조각 수다(파일 이름과 Tests·TerrainEditor·
// Editor·Source).
constexpr uint32 ServiceLevelsBelowEngine = 5;
constexpr uint64 ServiceMaxEngineFileBytes = 1024u * 1024u;
// 지형 subsystem을 catalog에 올리는 소유자 이름이다.
constexpr StringView ServiceSubsystemOwner = "TerrainEditorTests";
// FinalWeightBlending 칠 layer가 하나뿐일 때 정규화한 weight다.
constexpr int32 ServiceNormalizedWeight = 255;
// 저장 전 처리를 확인할 때 높이를 읽는 정점이다.
constexpr IntVec2 ServiceSampleVertex{0, 0};
// 지형 둘을 놓는 시험의 두 번째 지형 마커다.
constexpr Guid ServiceOtherTerrainGuid{0x7365727669636532ull, 2};
// 충돌 소스 시험의 물리 재질 패키지(grass layer info가 참조한다)와 값이다.
constexpr StringView ServiceIcePath = "/Game/Physics/Ice";
constexpr AssetId ServiceIceId{Guid{0x6963657068797369ull, 1}};
constexpr float ServiceIceFriction = 0.125f;
// 구멍 검사 시험의 지형 머티리얼 패키지다.
constexpr StringView ServiceGroundPath = "/Game/Materials/Ground";
constexpr AssetId ServiceGroundId{Guid{0x67726f756e643031ull, 1}};
constexpr float ServiceGrassMinimumWeight = 0.5f;

bool ServiceRegisterTerrainTypes(ModuleRegistration& modules) noexcept {
    // 물리 재질은 충돌 소스 시험이 만든다(layer info의 physicalMaterial 참조 대상).
    // 머티리얼은 구멍 검사 시험이 만든다.
    return RegisterTerrainTypes(modules).IsOk() && RegisterPhysicsAssetsTypes(modules).IsOk() &&
           RegisterMaterialTypes(modules).IsOk();
}

// 저장소 Engine 폴더 아래 relative 파일을 읽는다(시험 소스 위치 기준 —
// Terrain_HoleLayerEngineAsset과 같은 규칙, 1 MiB 안).
bool ServiceReadEngineFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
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
        types[0] = TerrainWorldSubsystem::Type();
        auto added = catalog.Add(ServiceSubsystemOwner, Span<const WorldSubsystemType>(types));
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    ~ServiceCatalog() {
        if (ready) {
            catalog.Remove(token);
        }
    }

    WorldSubsystemType types[1];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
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

// layer info의 섞기 방식 값이다(에셋 편집 명령 값).
FieldValue ServiceBlendValue(Allocator& allocator, TerrainLayerBlendMethod method) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Enum;
    field.type = GeneratedType<TerrainLayerBlendMethod>::Id();
    field.signedInteger = static_cast<int64>(method);
    return field;
}

// 주 지형 전체를 처리기로 병합한다(시험 지형은 만들기 예약을 비워 병합된 적이 없다).
bool ServiceMergeAll(ServiceTerrainScene& setup) noexcept {
    TerrainEditorMerge* merge = setup.service.Find(setup.GetWorld());
    auto scope = setup.History().BeginUnrecorded();
    return merge != nullptr && scope &&
           setup.Subsystem()
               .RequestFullMerge(OpsTerrainGuid(),
                                 TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)
               .IsOk() &&
           merge->ProcessPending().IsOk() && !setup.HasMerge();
}

} // namespace

// 칠 소스(5.7절 TN2d4c3): OpenAsset이 준 패키지가 아니라 대표 에셋을 읽어 MakePaintLayerBlend와
// 같은 값을 준다. 닫힌 패키지는 다시 열고, 없는 id NotFound, layer info가 아닌 에셋
// InvalidArgument, 열린 World가 없으면 NotReady, 구멍 layer는 /Engine 마운트에서 열려 구멍 마커를
// 갖는다.
TEST(TerrainEditor_PaintLayersOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, true));
    TerrainEditorPaintLayers paint(setup.services);
    TerrainPaintLayerBlend blend;
    auto early = paint.Find(OpsGrass, blend);
    CHECK(!early && early.Error() == ErrorCode::NotReady);

    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass,
                                TerrainLayerBlendMethod::PremultipliedAlphaBlending));
    REQUIRE(setup.level.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(setup.OpenLevel());
    TerrainPaintLayerBlend expected;
    REQUIRE(setup.ExpectedBlend(OpsGrass, expected));
    REQUIRE(paint.Find(OpsGrass, blend));
    CHECK(blend.layerInfo == OpsGrass && expected.layerInfo == OpsGrass);
    CHECK(blend.blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending &&
          blend.blendMethod == expected.blendMethod);
    CHECK(blend.blendGroup == expected.blendGroup && !blend.hole);

    EditorPackageSet& set = setup.Packages();
    REQUIRE(set.Close(OpsGrass));
    CHECK(set.Find(OpsGrass) == nullptr);
    TerrainPaintLayerBlend reopened;
    REQUIRE(paint.Find(OpsGrass, reopened));
    CHECK(set.Find(OpsGrass) != nullptr && reopened.layerInfo == OpsGrass &&
          reopened.blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);

    auto missing = paint.Find(OpsSand, blend);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto plain = paint.Find(FixedId(PlainAssetId), blend);
    CHECK(!plain && plain.Error() == ErrorCode::InvalidArgument);

    TerrainPaintLayerBlend hole;
    REQUIRE(paint.Find(EngineTerrainHoleLayerId, hole));
    CHECK(hole.hole && hole.layerInfo == EngineTerrainHoleLayerId);

    REQUIRE(setup.level.levels->Close());
    auto closed = paint.Find(OpsGrass, blend);
    CHECK(!closed && closed.Error() == ErrorCode::NotReady);
    CHECK(setup.EditorErrors() == 0);
}

// 충돌 소스(4.6절 5 TN3c1): layer info 대표 에셋의 최소 weight와 참조한 물리 재질의 대표 id,
// 물리 재질 값(source는 그 id). 물리 재질이 없는 layer info는 빈 id다. 닫힌 패키지는 다시 열고
// (참조한 물리 재질도 함께 열린다), 없는 id NotFound, layer info가 아닌 에셋 InvalidArgument,
// 물리 재질이 아닌 에셋도 InvalidArgument(실패는 out을 바꾸지 않는다), 열린 World가 없으면
// NotReady다.
TEST(TerrainEditor_CollisionSourceOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    TerrainEditorCollisionSource collision(setup.services);
    TerrainCollisionLayer layer;
    BodyMaterial body;
    auto early = collision.FindLayer(OpsGrass, layer);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    auto earlyBody = collision.FindBodyMaterial(ServiceIceId, body);
    CHECK(!earlyBody && earlyBody.Error() == ErrorCode::NotReady);

    REQUIRE(setup.MakePhysicalMaterial(ServiceIcePath, ServiceIceId, ServiceIceFriction));
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    REQUIRE(setup.SetLayerCollision(OpsGrass, ServiceGrassMinimumWeight, ServiceIceId));
    REQUIRE(setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None));
    REQUIRE(setup.level.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(setup.OpenLevel());

    REQUIRE(collision.FindLayer(OpsGrass, layer));
    CHECK(layer.minimumCollisionRelevanceWeight == ServiceGrassMinimumWeight);
    CHECK(layer.physicalMaterial == ServiceIceId);
    REQUIRE(collision.FindLayer(OpsRock, layer));
    CHECK(layer.minimumCollisionRelevanceWeight == 0.0f && layer.physicalMaterial.IsNull());
    REQUIRE(collision.FindBodyMaterial(ServiceIceId, body));
    CHECK(body.source == ServiceIceId);
    CHECK(body.friction == static_cast<double>(ServiceIceFriction));

    EditorPackageSet& set = setup.Packages();
    REQUIRE(set.Close(OpsGrass));
    REQUIRE(set.Close(ServiceIceId));
    TerrainCollisionLayer reopened;
    REQUIRE(collision.FindLayer(OpsGrass, reopened));
    CHECK(set.Find(OpsGrass) != nullptr);
    CHECK(reopened.minimumCollisionRelevanceWeight == ServiceGrassMinimumWeight);
    CHECK(reopened.physicalMaterial == ServiceIceId);

    auto missing = collision.FindLayer(OpsSand, layer);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto plain = collision.FindLayer(FixedId(PlainAssetId), layer);
    CHECK(!plain && plain.Error() == ErrorCode::InvalidArgument);
    auto material = collision.FindLayer(ServiceIceId, layer);
    CHECK(!material && material.Error() == ErrorCode::InvalidArgument);
    auto missingBody = collision.FindBodyMaterial(OpsSand, body);
    CHECK(!missingBody && missingBody.Error() == ErrorCode::NotFound);
    auto layerBody = collision.FindBodyMaterial(OpsGrass, body);
    CHECK(!layerBody && layerBody.Error() == ErrorCode::InvalidArgument);
    // 실패는 out을 바꾸지 않는다(layer는 rock 값, body는 ice 값 그대로).
    CHECK(layer.minimumCollisionRelevanceWeight == 0.0f && layer.physicalMaterial.IsNull());
    CHECK(body.source == ServiceIceId);
    CHECK(body.friction == static_cast<double>(ServiceIceFriction));

    REQUIRE(setup.level.levels->Close());
    auto closed = collision.FindLayer(OpsGrass, layer);
    CHECK(!closed && closed.Error() == ErrorCode::NotReady);
    CHECK(setup.EditorErrors() == 0);
}

// 서비스 수명(5.7절 TN2d4c3): 레벨 열기가 처리기를 만들어 달고 닫기가 뗀다. 같은 객체를 두 번
// 등록하면 같은 World의 두 번째 started가 InvalidArgument로 거부된다(Error 하나). 토큰을 놓으면
// 처리기가 빠지고, 열린 World에서 다시 등록하면 그 자리에서 단다.
TEST(TerrainEditor_WorldServiceLifecycle) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    TerrainEditorWorldService& service = setup.service;
    REQUIRE(setup.Register());
    CHECK(service.Count() == 0);

    REQUIRE(setup.OpenLevel());
    TerrainEditorMerge* merge = service.Find(setup.GetWorld());
    REQUIRE(merge != nullptr);
    CHECK(merge->IsAttached() && service.Count() == 1);

    auto twice = service.Register(ModuleLease{});
    CHECK(!twice && twice.Error() == ErrorCode::InvalidArgument);
    CHECK(service.Count() == 1 && service.Find(setup.GetWorld()) == merge);

    REQUIRE(setup.level.levels->Close());
    CHECK(service.Count() == 0);
    REQUIRE(setup.OpenLevel());
    CHECK(service.Count() == 1);

    setup.token.Reset();
    CHECK(service.Count() == 0 && service.Find(setup.GetWorld()) == nullptr);
    REQUIRE(setup.Register());
    TerrainEditorMerge* late = service.Find(setup.GetWorld());
    REQUIRE(late != nullptr);
    CHECK(late->IsAttached() && service.Count() == 1);
    CHECK(setup.EditorErrors() == 1);
}

// 같은 객체를 레벨 열기 전에 두 번 등록하면 두 번째 started가 거부되어 레벨 열기가 실패하고, 먼저
// 단 처리기는 ended로 빠진다(테이블이 빔, Error 하나). 두 번째 토큰을 놓으면 다시 열린다.
TEST(TerrainEditor_WorldServiceRegisteredTwice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    auto second = setup.service.Register(ModuleLease{});
    REQUIRE(second);
    EditorWorldServiceToken extra = Move(second.Value());
    CHECK(!setup.OpenLevel());
    CHECK(setup.service.Count() == 0);
    CHECK(setup.EditorErrors() == 1);

    extra.Reset();
    REQUIRE(setup.OpenLevel());
    CHECK(setup.service.Count() == 1);
    CHECK(setup.EditorErrors() == 1);
}

// 프레임 처리(5.7절 TN2d4c3): 기록 없는 구간의 edit layer 이름 바꾸기가 관찰자로 예약하고, 목록
// Tick이 서비스 tick으로 처리기 Tick을 불러 기록 없는 구간에서 처리한다(World 기록부 Warning 0).
// 토큰을 놓으면 처리기가 관찰자 목록에서 빠져 같은 편집이 예약하지 않는다.
TEST(TerrainEditor_WorldServiceTick) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    World& world = setup.GetWorld();
    TerrainEditorMerge* merge = setup.service.Find(world);
    REQUIRE(merge != nullptr);
    CHECK(!setup.HasMerge());

    auto renamed = setup.names.TryIntern("Renamed");
    REQUIRE(renamed);
    const uint32 warningsBefore = setup.BackendWarnings();
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(RenameTerrainEditLayer(world, setup.spawned.owner, OpsLayerGuid(OpsBase),
                                       renamed.Value()));
    }

    CHECK(setup.HasMerge() && merge->HasNewRequests());
    setup.services.Tick();
    CHECK(!setup.HasMerge() && !merge->HasNewRequests());

    setup.token.Reset();
    CHECK(setup.service.Find(world) == nullptr);
    auto again = setup.names.TryIntern("RenamedAgain");
    REQUIRE(again);
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(RenameTerrainEditLayer(world, setup.spawned.owner, OpsLayerGuid(OpsUpper),
                                       again.Value()));
    }

    CHECK(!setup.HasMerge());
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 편집 표시(7.8절 TN6a4): 서비스 tick이 보기 모드 콘솔 변수와 layer info의 표시 색을 표시에 넘기고,
// World가 끝나면 걷힌다. 없는 번호 1은 콘솔 변수가 거부한다.
TEST(TerrainEditor_ViewModeCVar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(terrain::RegisterTerrainConsoleSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.debug_view_mode",
                                 "1"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "terrain.debug_view_mode",
                                  "Lod"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());

    terrain_render_send::SendFakeScene scene;
    terrain_render_send::SendFakeMaterials materials(scene);
    materials.expectedMissing = RuntimeMaterialMissing::Report;
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false, &context));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    World& world = setup.GetWorld();
    CHECK(setup.service.FindDisplay(world) != nullptr);

    // 렌더 연결이 없으면 아무것도 만들지 않는다.
    setup.services.Tick();
    CHECK(materials.createdCount == 0);
    REQUIRE(world.SetRenderTerrainScene(&scene));
    REQUIRE(world.SetRenderMaterialScene(&materials));
    scene.Connect();
    setup.services.Tick();
    CHECK(setup.service.FindDisplay(world)->ViewMode() == TerrainViewMode::Lod);
    CHECK(materials.LiveCount() == TerrainDisplayMaterials::LodColorCount);

    // layer info의 표시 색은 열린 에셋에서 읽는다.
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    REQUIRE(setup.MakePhysicalMaterial(ServiceIcePath, ServiceIceId, ServiceIceFriction));
    TerrainEditorLayerColors colors(setup.services);
    REQUIRE(colors.Find(OpsGrass));
    CHECK(colors.Find(OpsSand).Error() == ErrorCode::NotFound);
    CHECK(colors.Find(ServiceIceId).Error() == ErrorCode::InvalidArgument);

    REQUIRE(setup.level.levels->Close());
    CHECK(materials.LiveCount() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 구멍 검사(14.7.4절 TN5f2): 서비스 tick이 처리기 뒤에 보고, 막힌 구멍이 새로 생기면 콜백을 한 번
// 부른다. 소스는 열린 머티리얼 패키지의 지금 값을 읽고, 머티리얼이 바뀐 알림 뒤에 다시 본다.
TEST(TerrainEditor_WorldServiceInvisibleHoles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    TerrainEditorHoleMaterials materials(setup.services);
    CHECK(materials.Find(ServiceGroundId).Error() == ErrorCode::NotReady);
    REQUIRE(setup.Register());
    uint32 notices = 0;
    setup.service.SetOnInvisibleHoles(
        Delegate<void()>::CreateLambda([&notices]() noexcept { ++notices; }));
    REQUIRE(setup.level.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    World& world = setup.GetWorld();
    TerrainEditorHoleCheck* holes = setup.service.FindHoleCheck(world);
    REQUIRE(holes != nullptr);
    setup.services.Tick();
    CHECK(notices == 0);

    EditorPackageSet& set = setup.Packages();
    {
        auto path = ParseLogicalPath(env.allocator, ServiceGroundPath);
        auto scope = setup.level.base.session.BeginWrite();
        REQUIRE(path && scope);
        REQUIRE(set.Create(path.Value(), GeneratedType<Material>::Id(), ServiceGroundId));
    }

    CHECK(materials.Find(FixedId(PlainAssetId)).Error() == ErrorCode::InvalidArgument);
    CHECK(materials.Find(ServiceIceId).Error() == ErrorCode::NotFound);
    auto masking = materials.Find(ServiceGroundId);
    REQUIRE(masking);
    CHECK(masking.Value() == TerrainHoleMasking::OverrideToMasked);

    REQUIRE(world.With<TerrainProxy>(setup.spawned.owner, [](TerrainProxy& value) noexcept {
        value.terrainMaterial.asset = ServiceGroundId;
    }));
    REQUIRE(
        world.With<TerrainComponent>(setup.spawned.component, [](TerrainComponent& value) noexcept {
            TerrainWeightmapAllocation hole(TerrainAllocator());
            hole.layerInfo.asset = EngineTerrainHoleLayerId;
            CHECK(value.weightmapLayerAllocations.TryPushBack(Move(hole)));
        }));
    const AssetId changed[] = {ServiceGroundId};
    setup.services.NotifyPackagesChanged(changed);
    setup.services.Tick();
    CHECK(notices == 0 && holes->InvisibleCount() == 0);

    // 엔진 기본으로 바꾸면 막힌다.
    {
        auto asset = setup.Representative(ServiceGroundId);
        REQUIRE(asset);
        auto writable = set.Registry().ResolveForWrite<Material>(set.Access(), asset.Value());
        REQUIRE(writable);
        auto material = writable.Value().Get();
        REQUIRE(material);
        material.Value()->traits.engineDefaultMaterial = true;
    }

    setup.services.NotifyPackagesChanged(changed);
    setup.services.Tick();
    CHECK(notices == 1 && holes->InvisibleCount() == 1);
    setup.services.NotifyPackagesChanged(changed);
    setup.services.Tick();
    CHECK(notices == 1);

    // 칠이 렌더 자료를 예약하면 다른 알림이 없어도 처리한 tick에 본다. heightmap만 예약해 시험이
    // 넣은 배치를 병합이 바꾸지 않게 한다.
    const auto setHole = [&](bool painted) noexcept {
        return world.With<TerrainComponent>(
            setup.spawned.component, [painted](TerrainComponent& value) noexcept {
                value.weightmapLayerAllocations.Clear();
                if (painted) {
                    TerrainWeightmapAllocation hole(TerrainAllocator());
                    hole.layerInfo.asset = EngineTerrainHoleLayerId;
                    CHECK(value.weightmapLayerAllocations.TryPushBack(Move(hole)));
                }
            });
    };
    REQUIRE(setHole(false));
    REQUIRE(setup.Subsystem().RequestRenderHeightmap(OpsTerrainGuid(), setup.spawned.component));
    setup.services.Tick();
    CHECK(notices == 1 && holes->InvisibleCount() == 0);
    REQUIRE(setHole(true));
    setup.services.Tick();
    CHECK(notices == 1);
    REQUIRE(setup.Subsystem().RequestRenderHeightmap(OpsTerrainGuid(), setup.spawned.component));
    setup.services.Tick();
    CHECK(notices == 2 && holes->InvisibleCount() == 1);
    setup.token.Reset();
    CHECK(setup.service.FindHoleCheck(world) == nullptr);
    CHECK(setup.EditorErrors() == 0);
}

// layer info 변경 알림(5.7절 TN2d4c3 — UE OnLayerInfoObjectDataChanged): 사용 테이블에 없는
// 패키지는 예약하지 않고, 쓰는 layer info는 지형 전체 weight 병합만 예약하며, 빈 목록(모름)은 layer
// info를 쓰는 지형을 예약한다. 다음 tick이 처리한다.
TEST(TerrainEditor_WorldServicePackagesChanged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    TerrainEditorMerge* merge = setup.service.Find(setup.GetWorld());
    REQUIRE(merge != nullptr);

    const AssetId other[] = {FixedId(PlainAssetId)};
    setup.services.NotifyPackagesChanged(other);
    CHECK(!setup.HasMerge() && !merge->HasNewRequests());

    const AssetId rock[] = {OpsRock};
    setup.services.NotifyPackagesChanged(rock);
    CHECK(merge->HasNewRequests());
    TerrainMergeBatch batch;
    REQUIRE(setup.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::Weightmap && batch.components.IsEmpty());

    setup.services.NotifyPackagesChanged(Span<const AssetId>());
    TerrainMergeBatch unknown;
    REQUIRE(setup.Subsystem().TakeMergeRequests(OpsTerrainGuid(), unknown));
    CHECK(unknown.full == TerrainMergeKind::Weightmap && unknown.components.IsEmpty());

    setup.services.NotifyPackagesChanged(rock);
    CHECK(setup.HasMerge());
    setup.services.Tick();
    CHECK(!setup.HasMerge() && !merge->HasNewRequests());
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 변경 알림은 그 layer info를 쓰는 지형만 예약한다(지형 둘 — grass만, rock과 이름만 있는 구멍
// 자리). 구멍 자리는 사용 테이블이 엔진 구멍 layer로 채우므로 그 변경에도 예약한다(UE는 구독하지
// 않는다 — 차이는 이것뿐).
TEST(TerrainEditor_WorldServicePackagesChangedFilter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    World& world = setup.GetWorld();
    const OpsTargetLayer grassOnly[] = {{.name = "Grass", .layerInfo = OpsGrass}};
    const OpsTargetLayer rockAndHole[] = {{.name = "Rock", .layerInfo = OpsRock},
                                          {.name = "Hole", .layerInfo = AssetId{}}};
    REQUIRE(OpsSpawnTerrain(world, setup.names, OpsLayerCount, false,
                            Span<const OpsTargetLayer>(grassOnly), setup.spawned));
    OpsSpawned other;
    REQUIRE(OpsSpawnTerrain(world, setup.names, OpsLayerCount, false,
                            Span<const OpsTargetLayer>(rockAndHole), other,
                            ServiceOtherTerrainGuid));
    TerrainWorldSubsystem& subsystem = setup.Subsystem();
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid()) &&
          !subsystem.HasMergeRequests(ServiceOtherTerrainGuid));

    const AssetId rock[] = {OpsRock};
    setup.services.NotifyPackagesChanged(rock);
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid()));
    TerrainMergeBatch rockBatch;
    REQUIRE(subsystem.TakeMergeRequests(ServiceOtherTerrainGuid, rockBatch));
    CHECK(rockBatch.full == TerrainMergeKind::Weightmap && rockBatch.components.IsEmpty());

    const AssetId grass[] = {OpsGrass};
    setup.services.NotifyPackagesChanged(grass);
    CHECK(!subsystem.HasMergeRequests(ServiceOtherTerrainGuid));
    TerrainMergeBatch grassBatch;
    REQUIRE(subsystem.TakeMergeRequests(OpsTerrainGuid(), grassBatch));
    CHECK(grassBatch.full == TerrainMergeKind::Weightmap);

    const AssetId hole[] = {EngineTerrainHoleLayerId};
    setup.services.NotifyPackagesChanged(hole);
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid()));
    TerrainMergeBatch holeBatch;
    REQUIRE(subsystem.TakeMergeRequests(ServiceOtherTerrainGuid, holeBatch));
    CHECK(holeBatch.full == TerrainMergeKind::Weightmap);

    setup.services.Tick();
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid()) &&
          !subsystem.HasMergeRequests(ServiceOtherTerrainGuid));
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// layer info를 쓰지 않는 지형(사용 테이블이 빔)은 어떤 변경 알림에도 예약하지 않는다(빈 목록 포함).
TEST(TerrainEditor_PaintLayersChangedUnused) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision());
    REQUIRE(merge.Attach());
    const AssetId grass[] = {OpsGrass};
    merge.ReservePaintLayersChanged(grass);
    merge.ReservePaintLayersChanged(Span<const AssetId>());
    CHECK(!editor.scene.HasMerge() && !merge.HasNewRequests());
    CHECK(editor.EditorWarnings() == 0);
}

// 끝에서 끝(5.7절 TN2d4c3): 에셋 편집 기록부로 grass layer info의 섞기 방식을
// FinalWeightBlending으로 바꾸면 알림이 weight 병합을 예약하고, 목록 Tick이 병합해 칠 소스가 새
// 값을 읽는다(grass 하나만 정규화되어 weight가 바뀐다). painted 편집 데이터는 Base·Upper grass가
// 더해져 255로 잘리므로 Upper weight를 먼저 지워 Base grass(200)만 남긴다. 구멍 weight는 /Engine
// 구멍 layer로 병합된다 (도구 Error 0). World 기록부 Warning 0.
TEST(TerrainEditor_WorldServiceLayerInfoEdit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, true));
    REQUIRE(setup.Register());
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    REQUIRE(setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None));
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(true));
    World& world = setup.GetWorld();
    TerrainEditorMerge* merge = setup.service.Find(world);
    REQUIRE(merge != nullptr);

    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        TerrainDiscardChangeSink discard;
        REQUIRE(ClearTerrainEditLayer(world, setup.spawned.owner, OpsLayerGuid(OpsUpper),
                                      TerrainEditLayerClearTargets::Weightmap, discard));
    }

    // 지금 섞기 값으로 한 번 병합한다.
    setup.services.NotifyPackagesChanged(Span<const AssetId>());
    setup.services.Tick();
    CHECK(!setup.HasMerge());
    const int32 before = OpsMergedWeight(world, OpsGrass);
    CHECK(before == OpsGrassWeight);

    EditorLevelSession& levels = *setup.level.levels;
    EditorPackageSet& set = setup.Packages();
    AssetEditing editing(setup.level.allocator, set, levels.Documents());
    REQUIRE(editing.Start());
    uint64 requests = 0;
    const auto header = [&requests](const AssetDocument& document) noexcept {
        CommandHeader made;
        made.requestId = ++requests;
        made.document = document.Id();
        made.expectedRevision = AnyRevision;
        return made;
    };

    const uint32 warningsBefore = setup.BackendWarnings();
    {
        EditorWorldAssetNotices notices(editing, setup.services);
        REQUIRE(notices.Start());
        auto opened = editing.OpenDocument(OpsGrass);
        REQUIRE(opened);
        auto asset = setup.Representative(OpsGrass);
        REQUIRE(asset);
        const ObjectHandle targets[] = {asset.Value()};
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(set.Registry(), set.Access(), targets[0], "blendMethod", path));
        REQUIRE(levels.Commands()
                    .SetProperty(header(*opened.Value()), targets, path.View(),
                                 ServiceBlendValue(setup.level.allocator,
                                                   TerrainLayerBlendMethod::FinalWeightBlending))
                    .IsSuccess());
        CHECK(setup.HasMerge() && merge->HasNewRequests());
        setup.services.Tick();
    }

    CHECK(!setup.HasMerge());
    CHECK(OpsMergedWeight(world, OpsGrass) == ServiceNormalizedWeight);
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.logs.ToolErrors() == 0);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 저장 전 처리(5.7절 TN2d5 — UE ALandscapeProxy::PreSave): 앞 처리가 실패해 남은 예약(새 예약
// 마커 없이 직접 예약)이 레벨 저장 직전 기록 없는 구간에서 처리된다. 저장 성공·레벨 깨끗·문서
// revision 오름(쓰기 묶음마다와 구간 닫기 통지 — 문서 규칙)·undo와 redo 수 그대로·World 기록부
// Warning 0. 서비스가 없을 때의 저장은 처리하지 않는다(병합 높이가 낡은 채). 먼저 서비스로 한 번
// 병합해 충돌 짝을 채우고 놓는다(데이터 없는 짝이면 등록의 열기 검사가 예약을 모두 처리한다 —
// 4.6절 5 TN3c3).
TEST(TerrainEditor_SaveProcessesLeftoverRequests) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(ServiceMergeAll(setup));
    setup.token.Reset();
    REQUIRE(!setup.HasMerge());
    World& world = setup.GetWorld();
    TerrainWorldSubsystem& subsystem = setup.Subsystem();
    const Optional<float> before = subsystem.SampleHeight(OpsTerrainGuid(), ServiceSampleVertex);
    REQUIRE(before);
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        TerrainDiscardChangeSink discard;
        REQUIRE(ClearTerrainEditLayer(world, setup.spawned.owner, OpsLayerGuid(OpsUpper),
                                      TerrainEditLayerClearTargets::Heightmap, discard));
    }

    REQUIRE(subsystem.RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
    REQUIRE(setup.level.SaveSettled());
    CHECK(setup.HasMerge() && !setup.LevelDirty());
    CHECK(subsystem.SampleHeight(OpsTerrainGuid(), ServiceSampleVertex).ValueOr(0.0f) == *before);

    REQUIRE(setup.Register());
    TerrainEditorMerge* merge = setup.service.Find(world);
    REQUIRE(merge != nullptr);
    CHECK(!merge->HasNewRequests() && !setup.LevelDirty());
    TransactionHistory& history = setup.History();
    const usize undo = history.UndoCount();
    const usize redo = history.RedoCount();
    const uint64 revision = setup.Revision();
    const uint32 warningsBefore = setup.BackendWarnings();
    REQUIRE(setup.level.SaveSettled());
    CHECK(!setup.HasMerge() && !setup.LevelDirty());
    CHECK(subsystem.SampleHeight(OpsTerrainGuid(), ServiceSampleVertex).ValueOr(*before) !=
          *before);
    CHECK(setup.Revision() > revision);
    CHECK(history.UndoCount() == undo && history.RedoCount() == redo);
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 저장 전 처리가 실패하면(칠 소스에 없는 layer info — NotFound) Error를 남기고 저장은 그대로
// 한다(UE PreSave도 막지 않는다). 예약은 다음 처리 지점에 남는다. 자동 저장 사본(copy)도 같은
// 처리다.
TEST(TerrainEditor_SaveMergeFailureKeepsSaving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(true));
    REQUIRE(setup.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Weightmap));
    REQUIRE(setup.level.SaveSettled());
    CHECK(setup.HasMerge() && !setup.LevelDirty());
    CHECK(setup.EditorErrors() == 1);

    setup.services.NotifySaving(FixedId(MainLevelId), true);
    CHECK(setup.HasMerge());
    CHECK(setup.EditorErrors() == 2);
    CHECK(setup.EditorWarnings() == 0);
}

// 재저장 목록(5.7절 TN2d5 — UE ULandscapeInfo::MarkModifiedPackagesAsDirty): 등록 맞추기가 원점에
// 놓인 region을 옮겨 목록에 넣는다. 서비스가 없을 때 저장한 뒤에도 목록은 남고, 열린 World에
// 등록하면 started가 region 패키지(레벨)를 dirty로 두고 목록을 비우며 문서 revision을 한 번
// 올린다(World 기록부 Warning 0).
TEST(TerrainEditor_ModifiedProxiesMarkedAtStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    ObjectHandle region;
    ObjectHandle regionComponent;
    REQUIRE(setup.SpawnRegion(region, regionComponent));
    REQUIRE(setup.ModifiedProxies() == 1u);
    REQUIRE(setup.level.SaveSettled());
    CHECK(!setup.LevelDirty() && setup.ModifiedProxies() == 1u);

    const uint64 revision = setup.Revision();
    const uint32 warningsBefore = setup.BackendWarnings();
    REQUIRE(setup.Register());
    CHECK(setup.ModifiedProxies() == 0u && setup.LevelDirty());
    CHECK(setup.Revision() == revision + 1);
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 열린 Transaction 동안에는 목록을 비우지 않고(그 Transaction에 기록 밖 마커를 켜지 않는다 —
// World 기록부 Warning 0), Transaction 끝 통지(Finalized)가 비운다. 시작 뒤 목록에 든 region도
// 다음 통지가 다룬다.
TEST(TerrainEditor_ModifiedProxiesAfterTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    World& world = setup.GetWorld();
    TerrainEditorMerge* merge = setup.service.Find(world);
    REQUIRE(merge != nullptr);
    ObjectHandle region;
    ObjectHandle regionComponent;
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(setup.SpawnRegion(region, regionComponent));
    }

    CHECK(setup.ModifiedProxies() == 1u);
    auto renamed = setup.names.TryIntern("Renamed");
    REQUIRE(renamed);
    const uint32 warningsBefore = setup.BackendWarnings();
    TransactionHistory& history = setup.History();
    auto id = history.Begin("Rename terrain edit layer");
    REQUIRE(id);
    REQUIRE(
        RenameTerrainEditLayer(world, setup.spawned.owner, OpsLayerGuid(OpsBase), renamed.Value()));
    merge->MarkModifiedProxies();
    CHECK(setup.ModifiedProxies() == 1u);
    REQUIRE(history.End(id.Value()));
    CHECK(setup.ModifiedProxies() == 0u && setup.LevelDirty());
    CHECK(history.UndoCount() == 1u);
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

namespace {

// 기록 Spawn 준비 단계로 region을 채운다(user는 component handle을 받을 ObjectHandle).
Result<void> ServicePrepareRegion(World& world, ObjectHandle actor, void* user) noexcept {
    return OpsFillRegion(world, actor, OpsLayerCount, false, *static_cast<ObjectHandle*>(user));
}

} // namespace

// 되살린 region(5.7절 TN2d5): 기록한 region Spawn을 undo한 뒤 주인의 공유 속성(castShadow)을 기록
// 없이 바꾸고 redo하면, 되살린 region을 등록 맞추기가 주인 값으로 고쳐 목록에 넣고 RedoApplied 통지
// 뒤 처리가 패키지를 dirty로 두고 목록을 비운다(World 기록부 Warning 0).
TEST(TerrainEditor_ModifiedProxiesAfterRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    World& world = setup.GetWorld();
    TransactionHistory& history = setup.History();
    ObjectHandle regionComponent;
    ObjectHandle region;
    {
        auto id = history.Begin("Spawn terrain region");
        REQUIRE(id);
        SpawnParams params;
        params.level = setup.level.levels->Level();
        auto spawned = editor::SpawnActorRecorded<TerrainRegion>(
            history, world, params, editor::SpawnPrepare{&ServicePrepareRegion, &regionComponent});
        REQUIRE(spawned);
        region = spawned.Value();
        REQUIRE(history.End(id.Value()));
    }

    CHECK(setup.ModifiedProxies() == 0u);
    REQUIRE(history.Undo());
    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(world.With<TerrainProxy>(
            setup.spawned.owner, [](TerrainProxy& proxy) noexcept { proxy.castShadow = false; }));
    }

    REQUIRE(setup.level.SaveSettled());
    CHECK(!setup.LevelDirty());
    const uint32 warningsBefore = setup.BackendWarnings();
    REQUIRE(history.Redo());
    CHECK(world.With<TerrainProxy>(region,
                                   [](TerrainProxy& proxy) noexcept { CHECK(!proxy.castShadow); }));
    CHECK(setup.ModifiedProxies() == 0u && setup.LevelDirty());
    CHECK(setup.BackendWarnings() == warningsBefore);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 패키지 dirty 추적기가 없는 기록부(레벨 문서 없는 Registry 편집)에서는 MarkPackages가 아무것도
// 하지 않으므로 목록을 비우지 않는다.
TEST(TerrainEditor_ModifiedProxiesWithoutTracker) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    CHECK(!editor.History().HasPackageTracker());
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision());
    REQUIRE(merge.Attach());
    const TerrainInfo* info = editor.scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    REQUIRE(info->ModifiedProxyCount() == 1u);
    merge.MarkModifiedProxies();
    merge.ProcessBeforeSave();
    CHECK(info->ModifiedProxyCount() == 1u);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

namespace {

// 열기 검사 시험의 어긋난 높이 차다(경계 정점 하나의 Base layer·병합 높이에 더한다).
constexpr uint16 ServiceMisalignedDelta = 64;
// 빠진 bulk 시험이 행에 넣는 없는 bulk id다.
constexpr uint32 ServiceMissingBulkId = 0x7777;
// 주인 component와 region component가 함께 갖는 경계 정점(지형 정점 좌표)이다.
constexpr IntVec2 ServiceSharedVertex{OpsQuads, 0};
// region component에서 그 정점의 배열 번호다(로컬 (0, 0)).
constexpr usize ServiceRegionSharedIndex = 0;
// region component의 칸 키다.
constexpr IntVec2 ServiceRegionKey{1, 0};
// 주인 component의 칸 키다.
constexpr IntVec2 ServiceOwnerKey{0, 0};
// 충돌 다시 열기 시험이 hook 없이 넣는 주인 collisionMipLevel이다.
constexpr int32 ServiceChangedMip = 1;

// 저장 → 닫기 → 다시 열기다(서비스가 등록되어 있으면 started가 열기 검사를 한다).
bool ServiceReopen(ServiceTerrainScene& setup) noexcept {
    return setup.level.SaveSettled() && static_cast<bool>(setup.level.levels->Close()) &&
           setup.OpenLevel();
}

// 주 지형 component들의 편집 소스 byte를 칸 키 행 우선 순서로 out 끝에 잇는다(병합 결과 포함).
bool ServiceEditBytes(ServiceTerrainScene& setup, Array<uint8>& out) noexcept {
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    Array<ObjectHandle> components(TerrainAllocator());
    if (info == nullptr || !info->ComponentsInRowMajorOrder(components)) {
        return false;
    }

    for (const ObjectHandle component : components) {
        auto written = setup.GetWorld().With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainComponentEditData* data = value.EditData();
                if (data == nullptr) {
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                return TerrainEditDataFormat::TryWrite(*data, out);
            });
        if (!written) {
            return false;
        }
    }

    return true;
}

// 주 지형 충돌 짝들의 데이터 byte(TerrainCollisionDataFormat)를 칸 키 행 우선 순서로 out 끝에
// 잇는다(짝이나 데이터가 없으면 거짓).
bool ServiceCollisionBytes(ServiceTerrainScene& setup, Array<uint8>& out) noexcept {
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    Array<ObjectHandle> components(TerrainAllocator());
    if (info == nullptr || !info->ComponentsInRowMajorOrder(components)) {
        return false;
    }

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        const ObjectHandle pair =
            key.HasValue() ? info->FindCollisionComponent(*key) : ObjectHandle{};
        auto written = setup.GetWorld().With<TerrainCollisionComponent>(
            pair, [&](TerrainCollisionComponent& value) noexcept -> Result<void> {
                const TerrainCollisionData* data = value.CollisionData();
                if (data == nullptr) {
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                return TerrainCollisionDataFormat::TryWrite(*data, out);
            });
        if (!written) {
            return false;
        }
    }

    return true;
}

// 주 지형 칸 key 짝의 복잡 형상 칸 수다(읽지 못하면 −1).
int32 ServiceCollisionQuads(ServiceTerrainScene& setup, IntVec2 key) noexcept {
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    const ObjectHandle pair = info == nullptr ? ObjectHandle{} : info->FindCollisionComponent(key);
    auto quads = setup.GetWorld().With<TerrainCollisionComponent>(
        pair, [](TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            return data == nullptr ? -1 : data->collisionSizeQuads;
        });
    return quads ? quads.Value() : -1;
}

bool ServiceSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 주 지형의 region component다(칸 (1, 0) — 없으면 null).
ObjectHandle ServiceRegionComponent(ServiceTerrainScene& setup) noexcept {
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    return info == nullptr ? ObjectHandle{} : info->FindComponent(ServiceRegionKey);
}

// region component의 bounds다.
Box<double> ServiceLocalBox(World& world, ObjectHandle component) noexcept {
    Box<double> box;
    CHECK(world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept { box = value.cachedLocalBox; }));
    return box;
}

bool ServiceSameBox(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min == right.min && left.max == right.max;
}

// 편집 API를 거치지 않고 region component 경계 정점의 Base layer 높이와 병합 높이를 바꾸고
// bounds를 지운다(계약 위반 상태 — 열기 검사가 맞추고 다시 병합해야 한다).
bool ServiceMisalign(World& world, ObjectHandle component) noexcept {
    auto changed = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept -> Result<void> {
            TerrainComponentEditData* data = value.EditData();
            TerrainEditLayerData* base =
                data == nullptr ? nullptr : data->FindLayer(OpsLayerGuid(OpsBase));
            if (base == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            base->heights[ServiceRegionSharedIndex] = static_cast<uint16>(
                base->heights[ServiceRegionSharedIndex] + ServiceMisalignedDelta);
            data->merged.heights[ServiceRegionSharedIndex] = static_cast<uint16>(
                data->merged.heights[ServiceRegionSharedIndex] + ServiceMisalignedDelta);
            value.cachedLocalBox = Box<double>();
            return Result<void>::Success();
        });
    return changed.IsOk();
}

// 열린 레벨 패키지의 행 가운데 target(component)의 행 bulk id를 없는 값으로 바꾼다(저장 산출물
// 칸 — LevelPackage 시험 DamageOpenRows의 BadBulk). 레벨을 닫은 뒤 부른다.
bool ServiceDropRowBulk(ServiceTerrainScene& setup, const EntityRef& target) noexcept {
    EditorPackageSet& set = setup.Packages();
    if (set.Find(FixedId(MainLevelId)) == nullptr && !set.Open(FixedId(MainLevelId))) {
        return false;
    }

    auto asset = setup.Representative(FixedId(MainLevelId));
    if (!asset) {
        return false;
    }

    auto borrowed = set.Registry().ResolveForWrite<LevelAsset>(set.Access(), asset.Value());
    if (!borrowed) {
        return false;
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return false;
    }

    for (LevelComponentData& row : pointer.Value()->componentData) {
        if (row.entity == target.entity && row.subPath.View() == target.subPath.View()) {
            row.data.bulkId = ServiceMissingBulkId;
            return true;
        }
    }

    return false;
}

} // namespace

// 저장·다시 열기(2.3절 TN2e): painted 지형과 region(component 둘)을 병합해 저장하고, 서비스를
// 등록한 채 세션을 닫았다 다시 열면(started 경로) 편집 소스 byte(병합 결과 포함)가 같고, 병합
// 예약이 없고(열기는 병합하지 않는다), 레벨이 깨끗하며, 재저장 목록이 비고, 행 읽기 실패가 없다.
TEST(TerrainEditor_LevelReopenKeepsEditData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, true));
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    REQUIRE(setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    // 막 연 문서의 revision이다(다시 연 문서도 열기 검사가 아무것도 하지 않으면 같다).
    const uint64 openedRevision = setup.Revision();
    REQUIRE(setup.SpawnTerrain(true));
    ObjectHandle region;
    ObjectHandle regionComponent;
    REQUIRE(setup.SpawnRegion(region, regionComponent, true));
    REQUIRE(ServiceMergeAll(setup));
    Array<uint8> before(env.allocator);
    REQUIRE(ServiceEditBytes(setup, before));

    const uint32 toolErrors = setup.logs.ToolErrors();
    REQUIRE(ServiceReopen(setup));
    Array<uint8> after(env.allocator);
    REQUIRE(ServiceEditBytes(setup, after));
    CHECK(!before.IsEmpty() && ServiceSameBytes(before, after));
    CHECK(!setup.HasMerge() && !setup.LevelDirty());
    CHECK(setup.Revision() == openedRevision);
    CHECK(setup.ModifiedProxies() == 0u);
    CHECK(setup.level.levels->OpenResult().failedComponentData == 0 &&
          !setup.level.levels->OpenResult().readOnly);
    CHECK(setup.logs.ToolErrors() == toolErrors);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 저장·다시 열기의 충돌(4.6절 5 TN3c3): 병합한 지형과 region을 저장하고 다시 열면 칸마다 충돌
// 데이터 byte가 같고 병합 예약·dirty가 없다. 주인 collisionMipLevel을 hook 없이 바꿔 저장하면 다시
// 열 때 열기 검사가 새 크기로 만들고 레벨이 dirty이며, 다시 저장해 열면 그대로 깨끗하다.
TEST(TerrainEditor_LevelReopenKeepsCollision) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, true));
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    REQUIRE(setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None));
    REQUIRE(setup.MakePhysicalMaterial(ServiceIcePath, ServiceIceId, ServiceIceFriction));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(true));
    ObjectHandle region;
    ObjectHandle regionComponent;
    REQUIRE(setup.SpawnRegion(region, regionComponent, true));
    // source 있는 재질(에셋 값 사본)도 다시 열 때 그대로여야 한다. 기본 물리 재질은 region이
    // 물려받는 공유 속성이라 둘 다 같게 둔다(다르면 다시 열 때 등록이 region을 맞춰 레벨이
    // dirty가 된다).
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        const ObjectHandle proxies[] = {setup.spawned.owner, region};
        for (const ObjectHandle proxyHandle : proxies) {
            REQUIRE(
                setup.GetWorld().With<TerrainProxy>(proxyHandle, [](TerrainProxy& proxy) noexcept {
                    proxy.defaultPhysicalMaterial.asset = ServiceIceId;
                }));
        }
    }

    REQUIRE(ServiceMergeAll(setup));
    Array<uint8> before(env.allocator);
    REQUIRE(ServiceCollisionBytes(setup, before));

    REQUIRE(ServiceReopen(setup));
    Array<uint8> after(env.allocator);
    REQUIRE(ServiceCollisionBytes(setup, after));
    CHECK(!before.IsEmpty() && ServiceSameBytes(before, after));
    CHECK(!setup.HasMerge() && !setup.LevelDirty());

    // hook 없이 바꾼 mip(색인 밖에서 바꾼 값처럼)을 저장한다. 다시 연 World의 handle은 색인에서
    // 찾는다.
    const int32 savedQuads = ServiceCollisionQuads(setup, ServiceOwnerKey);
    REQUIRE(savedQuads > 0);
    {
        const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
        REQUIRE(info != nullptr);
        const ObjectHandle owner = info->Owner();
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(setup.GetWorld().With<TerrainProxy>(owner, [](TerrainProxy& proxy) noexcept {
            proxy.collisionMipLevel = ServiceChangedMip;
        }));
        setup.History().MarkPackages(Span<const ObjectHandle>(&owner, 1));
    }

    REQUIRE(ServiceReopen(setup));
    const int32 rebuiltQuads = ServiceCollisionQuads(setup, ServiceOwnerKey);
    CHECK(rebuiltQuads > 0 && rebuiltQuads < savedQuads);
    CHECK(!setup.HasMerge() && setup.LevelDirty());

    REQUIRE(ServiceReopen(setup));
    CHECK(ServiceCollisionQuads(setup, ServiceOwnerKey) == rebuiltQuads);
    CHECK(!setup.HasMerge() && !setup.LevelDirty());
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 열기 겹침 맞춤(2.3절 TN2e): 편집 API를 거치지 않고 region 경계 정점의 Base·병합 높이를 어긋나게
// 저장하면 다시 열 때 맞춤 Error가 평면마다 하나(둘)이고, 값이 주인 쪽(sectionBase가 작은 쪽)으로
// 맞고, 그 지형을 다시 병합해(예약 없음) 지운 bounds가 되살아나며, 레벨이 dirty다. 다시 저장해
// 열면 Error가 없고 깨끗하다.
TEST(TerrainEditor_LevelOpenReconcilesSharedVertices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    const uint64 openedRevision = setup.Revision();
    REQUIRE(setup.SpawnTerrain(false));
    ObjectHandle region;
    ObjectHandle regionComponent;
    REQUIRE(setup.SpawnRegion(region, regionComponent));
    REQUIRE(ServiceMergeAll(setup));
    World& world = setup.GetWorld();
    const Optional<float> expected =
        setup.Subsystem().SampleHeight(OpsTerrainGuid(), ServiceSharedVertex);
    REQUIRE(expected);
    const Box<double> merged = ServiceLocalBox(world, regionComponent);
    REQUIRE(!ServiceSameBox(merged, Box<double>()));
    REQUIRE(ServiceMisalign(world, regionComponent));

    const uint32 toolErrors = setup.logs.ToolErrors();
    REQUIRE(ServiceReopen(setup));
    World& reopened = setup.GetWorld();
    CHECK(setup.logs.ToolErrors() - toolErrors == 2u);
    const Optional<float> sampled =
        setup.Subsystem().SampleHeight(OpsTerrainGuid(), ServiceSharedVertex);
    REQUIRE(sampled);
    CHECK(*sampled == *expected);
    const ObjectHandle fixed = ServiceRegionComponent(setup);
    REQUIRE(!fixed.IsNull());
    CHECK(ServiceSameBox(ServiceLocalBox(reopened, fixed), merged));
    CHECK(!setup.HasMerge() && setup.LevelDirty());
    // 맞춤·재저장 목록 통지는 구간 닫기 한 번이고 다시 병합한 쓰기 묶음도 올린다.
    CHECK(setup.Revision() > openedRevision);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);

    const uint32 errorsAfterFix = setup.logs.ToolErrors();
    REQUIRE(ServiceReopen(setup));
    CHECK(setup.logs.ToolErrors() == errorsAfterFix);
    CHECK(!setup.LevelDirty());
}

// 빠진 bulk와 지형 둘(2.3절 TN2e): 둘째 지형 component 행의 bulk를 없애고 열면 열기는 성공하고 행
// 실패 하나·읽기 전용이다. 그 지형은 묶음 열기 Error와 열기 검사 Warning 하나로 건너뛰고, 어긋난
// 첫 지형은 맞춤 Error 둘로 맞춰지며 읽기 전용 레벨도 dirty다.
TEST(TerrainEditor_LevelOpenSkipsTerrainWithoutData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.Register());
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.SpawnTerrain(false));
    ObjectHandle region;
    ObjectHandle regionComponent;
    REQUIRE(setup.SpawnRegion(region, regionComponent));
    World& world = setup.GetWorld();
    OpsSpawned other;
    REQUIRE(OpsSpawnTerrain(world, setup.names, OpsLayerCount, false, {}, other,
                            ServiceOtherTerrainGuid, setup.level.levels->Level()));
    auto target = world.MakeEntityRef(env.allocator, other.component, setup.level.levels->Level());
    REQUIRE(target);
    REQUIRE(ServiceMergeAll(setup));
    const Optional<float> expected =
        setup.Subsystem().SampleHeight(OpsTerrainGuid(), ServiceSharedVertex);
    REQUIRE(expected);
    const TerrainInfo* otherInfo = setup.Subsystem().FindInfo(ServiceOtherTerrainGuid);
    REQUIRE(otherInfo != nullptr);
    const usize otherPairs = otherInfo->CollisionComponentCount();
    REQUIRE(ServiceMisalign(world, regionComponent));
    REQUIRE(setup.level.SaveSettled());
    REQUIRE(setup.level.levels->Close());
    REQUIRE(ServiceDropRowBulk(setup, target.Value()));

    const uint32 toolErrors = setup.logs.ToolErrors();
    REQUIRE(setup.OpenLevel());
    CHECK(setup.level.levels->OpenResult().failedComponentData == 1 &&
          setup.level.levels->OpenResult().readOnly);
    CHECK(setup.logs.ToolErrors() - toolErrors == 3u);
    CHECK(setup.EditorWarnings() == 1);
    CHECK(setup.EditorErrors() == 0);
    // 건너뛴 지형은 충돌 짝도 그대로다(만들기·없애기·예약 없음 — 4.6절 5).
    otherInfo = setup.Subsystem().FindInfo(ServiceOtherTerrainGuid);
    REQUIRE(otherInfo != nullptr);
    CHECK(otherInfo->CollisionComponentCount() == otherPairs);
    CHECK(!setup.Subsystem().HasMergeRequests(ServiceOtherTerrainGuid));
    const Optional<float> sampled =
        setup.Subsystem().SampleHeight(OpsTerrainGuid(), ServiceSharedVertex);
    REQUIRE(sampled);
    CHECK(*sampled == *expected);
    CHECK(!setup.HasMerge() && setup.LevelDirty());
}

} // namespace rocks::test::terrain_editor::world_service_tests_file

#endif
