#pragma once

#include <AnimationTools/AnimationClipCook.h>
#include <AnimationTools/AnimationCompositionCook.h>
#include <AssetCooker/CookProcessor.h>
#include <AudioTools/SoundClipCook.h>
#include <AudioTools/WaveTableBankCook.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssetTools/CurveTableCook.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialEditorShaderSetRebuilder.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MeshComponentCook/SplineMeshCollisionCooker.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <PlumeCook/PlumeEmitterCook.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PrefabEditor/PrefabCook.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <TerrainMaterial/TerrainLayerPreview.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/Cook/TerrainGrassTypeCook.h>
#include <TerrainTools/Polyte/TerrainPolyteGenerator.h>
#include <TextureTools/TextureCook.h>
#include <UiAssetTools/RichTextStyleSheetCook.h>
#include <UiAssetTools/WidgetAssetCook.h>

// 제품 에셋 쿠킹 처리기 묶음이다(Docs/Design/MeshAnimationAssets 13.1절 1, RocksStrata 39장
// STD212). 명령 실행 파일(asset-cook)과 에디터 에셋 소스 호스트(EditorAssetSourceHost)가 같은
// 처리기 목록으로 쿠킹한다. 쿠킹 등록 칸(AssetCookProcessorSetup)은 함수 하나 + state라 처리기를
// 이 묶음 하나로 건다. 타입 hook 묶음은 ProductAssetHooks 모듈에 있다(RocksStrata 22장 STD42).
//
// 머티리얼 셰이더 묶음의 프로세스 전역 소스(MaterialCookShaderBundles — 쿠킹 산출물 단계가 쓴다)
// 연결은 이 묶음에 없다. 산출물 단계를 돌리는 명령 실행 파일이 등록 뒤 MaterialCookRunBinding으로
// 건다(소스 쿠킹에는 산출물 단계가 없고, 걸면 같은 프로세스의 다른 쿠킹이 Busy가 된다).
//
// 사용 예:
//   ProductCookProcessors cook(allocator);
//   cook.settings = &settings.Context();      // 물리·navigation 설정을 읽을 문맥
//   DefaultCookProcessor fallback;
//   CookProcessorTable table(allocator, types, fallback);
//   if (auto registered = RegisterProductCookProcessors(&cook, table); !registered) { ... }
//
// 수명: 묶음은 그것을 등록한 테이블보다 오래 산다. 등록한 테이블을 쓰는 동안 옮기거나 파괴하지
// 않는다.
namespace rocks {

// 제품 쿠킹 처리기다. 머티리얼 처리기는 등록 때 형식 정의 사실을 읽고 실행 안 셰이더 묶음 테이블을
// 건다(MaterialSystem 12.8절 MS3d4).
struct ProductCookProcessors {
    explicit ProductCookProcessors(Allocator& allocator) noexcept
        : soundGraph(allocator), plumeSystem(allocator), level(allocator), prefab(allocator),
          material(allocator, {}, nullptr), splineMeshCollision(allocator), formats(allocator),
          bundles(allocator) {
    }

    // 프로세스 설정 문맥이다(PhysicsModule 7.1.30절 PH6e3c — asset-cook은 쿠킹 프로젝트 층을 넣은
    // 뒤 등록하므로 등록 때 읽는다). null(설정 부팅 실패)이면 등록이 실패한다.
    config::ConfigContext* settings = nullptr;
    TextureCookProcessor texture;
    StaticMeshCookProcessor staticMesh;
    SkeletalMeshCookProcessor skeletalMesh;
    // physics asset 쿠킹 hull(PhysicsModule 9.9.3절 PH9e4 — 정적 메시와 같은 프로젝트 물리 설정).
    PhysicsAssetCookProcessor physicsAsset;
    AnimationClipCookProcessor animationClip;
    AnimationCompositionCookProcessor animationComposition;
    SoundClipCookProcessor soundClip;
    SoundGraphCookProcessor soundGraph;
    // WaveTable bank(AudioSystem 3.57.47절 f10b — 곡선·원본을 테이블로 굽는다).
    WaveTableBankCookProcessor waveTableBank;
    CurveTableCookProcessor curveTable;
    // PlumeSystem(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md PU5h3b2 —
    // 시스템 컴파일 결과를 쿠킹 패키지에 싣는다).
    PlumeSystemCookProcessor plumeSystem;
    // PlumeEmitter(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md PU6b — Sprite 렌더러
    // cutout을 구워 싣는다).
    PlumeEmitterCookProcessor plumeEmitter;
    // WidgetAsset(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md — 컴파일 검증 뒤
    // 기본 쓰기).
    WidgetAssetCookProcessor widgetAsset;
    // 서식 텍스트 스타일 시트(UiToolkit 53.9.2절 7항 — 항목 검사 뒤 기본 쓰기).
    RichTextStyleSheetCookProcessor richTextStyleSheet;
    // 레벨(LevelPackage 4.1절 — 등록이 처리기 테이블의 TypeRegistry를 건다).
    LevelCookProcessor level;
    // 프리팹(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37절 — 쿠킹 평탄화, 등록이 처리기 테이블의
    // TypeRegistry를 건다). 레벨 처리기의 PrefabPlacement 배치 쿠커이기도 하다(16.37.3절 B1).
    PrefabCookProcessor prefab;
    // 레벨 조명 자료(Docs/Design/Ignis 14.6.9절 IG1c2 — 프로파일이 쓰지 않는 라이트맵 텍스처를
    // 뺀다).
    LevelLightingDataCookProcessor levelLightingData;
    MaterialCookProcessor material;
    // 실행 안 테이블·너겟에 Record가 없는 재사용 머티리얼의 묶음을 에디터 패키지로 다시
    // 만든다(MS3d4b).
    MaterialEditorShaderSetRebuilder rebuilder{material};
    // 변형 인스턴스 쿠킹은 머티리얼 처리기를 빌린다(MaterialSystem 12.9절 MS6b2).
    MaterialInstanceCookProcessor materialInstance{material};
    // 지형 조합 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Terrain 14.5.1절).
    TerrainMaterialCombination terrainCombination;
    // 칠 layer 썸네일의 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Terrain 14.5.2절).
    TerrainLayerPreview terrainLayerPreview;
    // 지형의 Polyte 메시를 만드는 파생 에셋 생성기다(Docs/Design/Terrain 16.2절). Polyte를 켠
    // 대상에서만 쿠킹한다.
    TerrainPolyteGenerator terrainPolyte;
    // 레벨 처리기가 지형 component와 지형 충돌 행을 쿠킹할 때 부른다(Docs/Design/Terrain 9.7.5절).
    // 충돌 형상은 정적 메시와 같은 프로젝트 물리 설정으로 만든다.
    TerrainComponentDataCooker terrainComponents;
    TerrainCollisionDataCooker terrainCollision;
    // 휘는 메시의 충돌을 레벨 행으로 굽는다(Docs/Design/EngineRuntime 46.6절). 정적 메시와 같은
    // 프로젝트 물리 설정을 쓴다.
    SplineMeshCollisionCooker splineMeshCollision;
    // 지형 grass 종류(Docs/Design/Terrain 6.8.2절 — 화면이 있는 대상에서 메시와 머티리얼까지
    // 쿠킹한다).
    TerrainGrassTypeCookProcessor terrainGrassType;
    // 머티리얼 처리기가 빌리는 형식 사실과 실행 안 셰이더 묶음 테이블이다.
    Array<shader::ShaderFormatFacts> formats;
    MaterialShaderBundleTable bundles;
    // 등록했는지다(묶음 하나는 테이블 하나에 한 번만 등록한다 — RegisterProductCookProcessors).
    bool registered = false;
};

// state(ProductCookProcessors*)의 처리기를 table에 차례로 등록한다(머티리얼은 형식 정의를 읽고
// 실행 안 셰이더 묶음 테이블을 건다, 정적 메시·physics asset은 settings의 PhysicsSettings를 받는다
// — PhysicsModule 7.1.30절 PH6e3c·9.9.3절 PH9e4). 오류: null state InvalidArgument,
// ConfigureStaticMeshCookPhysics·ConfigurePhysicsAssetCookPhysics의 오류(settings null
// InvalidArgument·PhysicsSettings 미등록 NotFound·검증 거부 InvalidArgument — Error 로그), 형식
// 정의 읽기 오류, 처음 실패한 등록의 오류. 한 state는 한 번만 등록한다. 다시 부르면(실패한 뒤도)
// InvalidArgument다 — 형식 테이블을 다시 읽으면 앞 등록에 건 형식 view·전역 binding이 낡는다.
ROCKS_PRODUCTCOOKPROCESSORS_API Result<void>
RegisterProductCookProcessors(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
