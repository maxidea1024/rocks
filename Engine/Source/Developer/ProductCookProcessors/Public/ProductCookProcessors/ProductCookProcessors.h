#pragma once

#include <AbilitiesCook/AbilityCueCook.h>
#include <AbilitiesCook/AbilityDefinitionCook.h>
#include <AbilitiesCook/AbilityEffectCook.h>
#include <AbilitiesCook/AbilityInputMapCook.h>
#include <AbilitiesCook/AbilityKitCook.h>
#include <AbilitiesCook/TagEffectTableCook.h>
#include <AnimationGraphTools/AnimationGraphCook.h>
#include <AnimationTools/AnimationClipCook.h>
#include <AnimationTools/AnimationBlendCook.h>
#include <AnimationTools/AnimationCompositionCook.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <AudioTools/SoundClipCook.h>
#include <AudioTools/WaveTableBankCook.h>
#include <ControlRigTools/ControlRigCook.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssetTools/CurveTableCook.h>
#include <FontTools/FontCook.h>
#include <FontTools/FontFaceCook.h>
#include <FontTools/TextLibraryDataCook.h>
#include <GameFeaturesCook/GameFeatureDataCook.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelHlodDataCook.h>
#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialEditorShaderSetRebuilder.h>
#include <MaterialCook/MaterialFunctionCookProcessor.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MeshComponentCook/SplineMeshCollisionCooker.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <PlumeCook/PlumeChannelCook.h>
#include <PlumeCook/PlumeEmitterCook.h>
#include <PlumeCook/PlumeStaticSwitchMaterial.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PrefabEditor/PrefabCook.h>
#include <ProductCookProcessors/PluginCookProcessors.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <Tags/TagDictionary.h>
#include <TerrainMaterial/TerrainLayerPreview.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/Cook/TerrainGrassTypeCook.h>
#include <TerrainTools/Polyte/TerrainPolyteGenerator.h>
#include <TextureTools/RenderTargetTextureCook.h>
#include <TextureTools/RuntimeVirtualTextureCook.h>
#include <TextureTools/SparseVolumeTextureCook.h>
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
//   ProductCookProcessors cook(allocator, &layout); // 태그 원본을 찾을 프로젝트 배치
//   cook.settings = &settings.Context();      // 물리·navigation 설정을 읽을 문맥
//   DefaultCookProcessor fallback;
//   CookProcessorTable table(allocator, types, fallback);
//   if (auto registered = RegisterProductCookProcessors(&cook, table); !registered) { ... }
//   // 플러그인의 처리기(Docs/Design/BuildTargets 3.13절)
//   if (auto registered = RegisterPluginCookProcessors(modules, cook, table); !registered) { ... }
//
// 수명: 묶음은 그것을 등록한 테이블보다 오래 산다. 등록한 테이블을 쓰는 동안 옮기거나 파괴하지
// 않는다.
namespace rocks {

class ProjectLayout;

// 제품 쿠킹 처리기다. 머티리얼 처리기는 등록 때 형식 정의 사실을 읽고 실행 안 셰이더 묶음 테이블을
// 건다(MaterialSystem 12.8절 MS3d4).
struct ProductCookProcessors {
    // project는 layout이다. 아직 모르면 null을 주고 등록하기 전에 넣는다.
    ProductCookProcessors(Allocator& allocator, const ProjectLayout* project) noexcept
        : layout(project), animationGraph(allocator), controlRig(allocator), soundGraph(allocator),
          plumeSystem(allocator), level(allocator), prefab(allocator), tags(allocator),
          abilityEffect(allocator), abilityKit(allocator), abilityCue(allocator),
          material(allocator, {}, nullptr), splineMeshCollision(allocator), formats(allocator),
          bundles(allocator), pluginSets(allocator) {
    }

    // 프로세스 설정 문맥이다(PhysicsModule 7.1.30절 PH6e3c — asset-cook은 쿠킹 프로젝트 층을 넣은
    // 뒤 등록하므로 등록 때 읽는다). null(설정 부팅 실패)이면 등록이 실패한다.
    config::ConfigContext* settings = nullptr;
    // 쿠킹하는 프로젝트의 배치다(Docs/Design/Abilities 3.6절). 등록할 때 엔진·프로젝트·켜진
    // 플러그인의 `Config/Tags`를 읽어 tags를 만든다. 등록할 때만 읽는다. null이면 태그 사전이 없어
    // 능력 효과와 태그 효과 테이블의 쿠킹만 실패한다.
    const ProjectLayout* layout;
    TextureCookProcessor texture;
    // sparse volume texture(Docs/Design/Renderer 48.11절 7).
    SparseVolumeTextureCookProcessor sparseVolumeTexture;
    RenderTargetTextureCookProcessor renderTargetTexture;
    // 런타임 가상 텍스처(Docs/Design/VirtualTexture 5.1절 — 만들 수 없는 값이면 쿠킹 오류).
    RuntimeVirtualTextureCookProcessor runtimeVirtualTexture;
    StaticMeshCookProcessor staticMesh;
    SkeletalMeshCookProcessor skeletalMesh;
    // physics asset 쿠킹 hull(PhysicsModule 9.9.3절 PH9e4 — 정적 메시와 같은 프로젝트 물리 설정).
    PhysicsAssetCookProcessor physicsAsset;
    AnimationClipCookProcessor animationClip;
    AnimationCompositionCookProcessor animationComposition;
    AnimationBlendCookProcessor animationBlend;
    // 애니메이션 그래프(Docs/Design/AnimationGraph 13.10절 — 문서를 컴파일해 싣는다).
    AnimationGraphCookProcessor animationGraph;
    // 컨트롤 rig(Docs/Design/ControlRig 8.9절 — 문서를 컴파일해 싣는다).
    ControlRigCookProcessor controlRig;
    SoundClipCookProcessor soundClip;
    SoundGraphCookProcessor soundGraph;
    // WaveTable bank(AudioSystem 3.57.47절 f10b — 곡선·원본을 테이블로 굽는다).
    WaveTableBankCookProcessor waveTableBank;
    CurveTableCookProcessor curveTable;
    // 글꼴(Docs/Design/Font 14.5절 — 실행이 거부할 글꼴이면 쿠킹 오류, 글꼴 파일은 로딩 방식대로
    // 둔다).
    FontFaceCookProcessor fontFace;
    FontCookProcessor font;
    // 텍스트 라이브러리의 자료(Docs/Design/Font 15.3절 — 화면이 없는 프로파일에서는 비운다).
    TextLibraryDataCookProcessor textLibraryData;
    // PlumeSystem(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md PU5h3b2 —
    // 시스템 컴파일 결과를 쿠킹 패키지에 싣는다).
    PlumeSystemCookProcessor plumeSystem;
    // PlumeEmitter(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md PU6b — Sprite 렌더러
    // cutout을 구워 싣는다).
    PlumeEmitterCookProcessor plumeEmitter;
    // PlumeChannel(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md PU11b1 —
    // 런타임과 같은 변수 검사 뒤 기본 쓰기).
    PlumeChannelCookProcessor plumeChannel;
    // WidgetAsset(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md — 컴파일 검증 뒤
    // 기본 쓰기).
    WidgetAssetCookProcessor widgetAsset;
    // 서식 텍스트 스타일 시트(UiToolkit 53.9.2절 7항 — 항목 검사 뒤 기본 쓰기).
    RichTextStyleSheetCookProcessor richTextStyleSheet;
    // 레벨(LevelPackage 4.1절 — 등록이 처리기 테이블의 TypeRegistry를 건다).
    LevelCookProcessor level;
    LevelHlodDataCookProcessor levelHlodData;
    // 에디터 도구만 읽는 설정 에셋이 함께 쓴다(HLOD 층).
    ToolInputCookProcessor toolInput;
    // 프리팹(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37절 — 쿠킹 평탄화, 등록이 처리기 테이블의
    // TypeRegistry를 건다). 레벨 처리기의 PrefabPlacement 배치 쿠커이기도 하다(16.37.3절 B1).
    PrefabCookProcessor prefab;
    // 레벨 조명 자료(Docs/Design/Ignis 14.6.9절 IG1c2 — 프로파일이 쓰지 않는 라이트맵 텍스처를
    // 뺀다).
    LevelLightingDataCookProcessor levelLightingData;
    // 게임 기능 데이터(Docs/Design/ModularGameplay 6.3절 — 켤 수 없는 기능이면 쿠킹 오류).
    GameFeatureDataCookProcessor gameFeatureData;
    // 능력과 능력 효과, 태그 효과 테이블, 능력 입력 표, AbilityKit이 쓰는 태그의 사전이다. 등록할
    // 때 만들고 그 뒤에는 바꾸지 않는다.
    tags::TagDictionary tags;
    // 능력 효과(Docs/Design/Abilities 3.6절 — 적용할 수 없는 효과면 쿠킹 오류).
    AbilityEffectCookProcessor abilityEffect;
    // 태그 효과 테이블(Docs/Design/Abilities 5.7절 — 쓸 수 없는 테이블이면 쿠킹 오류).
    TagEffectTableCookProcessor tagEffectTable;
    // 능력 정의(Docs/Design/Abilities 6.1절 — 쓸 수 없는 정의면 쿠킹 오류).
    AbilityDefinitionCookProcessor abilityDefinition;
    // 능력 입력 표(Docs/Design/Abilities 6.7절 — 쓸 수 없는 표면 쿠킹 오류).
    AbilityInputMapCookProcessor abilityInputMap;
    // 능력, 효과, 수치 묶음의 목록(Docs/Design/Abilities 11.2.1절 — 줄 수 없는 목록이면 쿠킹 오류).
    AbilityKitCookProcessor abilityKit;
    // 연출 에셋(Docs/Design/Abilities 8.5절 — 낼 수 없거나 태그가 겹치면 쿠킹 오류).
    AbilityCueCookProcessor abilityCue;
    MaterialCookProcessor material;
    // 실행 안 테이블·너겟에 Record가 없는 재사용 머티리얼의 묶음을 에디터 패키지로 다시
    // 만든다(MS3d4b).
    MaterialEditorShaderSetRebuilder rebuilder{material};
    // 변형 인스턴스 쿠킹은 머티리얼 처리기를 빌린다(MaterialSystem 12.9절 MS6b2).
    MaterialInstanceCookProcessor materialInstance{material};
    // 함수를 거쳐 텍스처까지 대상에 넣는 판정이다(MaterialSystem 12.8절 개정 184).
    MaterialFunctionCookProcessor materialFunction{material};
    // 에셋이 고른 Sparks 클래스의 쿠킹 공급이다. 등록이 테이블에 걸고
    // SetProductScriptClassCookSource가 공급을
    // 바꾼다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절).
    ScriptClassCookSourceLink scriptClasses;
    // 지형 조합 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Terrain 14.5.1절).
    TerrainMaterialCombination terrainCombination;
    // 칠 layer 썸네일의 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Terrain 14.5.2절).
    TerrainLayerPreview terrainLayerPreview;
    // Plume 렌더러의 static bool 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Plume/
    // 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절).
    PlumeStaticSwitchMaterial plumeStaticSwitch;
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
    // 플러그인이 더한 처리기 묶음이다(RegisterPluginCookProcessors가 채운다 — Docs/Design/
    // BuildTargets 3.13절). 위의 제품 처리기를 빌릴 수 있어 그 뒤에 둔다(먼저 사라진다).
    Array<UniquePtr<PluginCookProcessorSet>> pluginSets;
    // 등록했는지다(묶음 하나는 테이블 하나에 한 번만 등록한다 — RegisterProductCookProcessors).
    bool registered = false;
};

// state(ProductCookProcessors*)의 처리기를 table에 차례로 등록한다(머티리얼은 형식 정의를 읽고
// 실행 안 셰이더 묶음 테이블을 건다, 정적 메시·physics asset은 settings의 PhysicsSettings를 받는다
// — PhysicsModule 7.1.30절 PH6e3c·9.9.3절 PH9e4). 오류: null state InvalidArgument,
// ConfigureStaticMeshCookPhysics·ConfigurePhysicsAssetCookPhysics의 오류(settings null
// InvalidArgument·PhysicsSettings 미등록 NotFound·검증 거부 InvalidArgument — Error 로그), 형식
// 정의 읽기 오류, 처음 실패한 등록의 오류. 태그 원본의 오류는 등록을 막지 않는다. Error로 남기고
// 능력 효과의 쿠킹만 실패한다(할당 실패는 등록 오류다). 한 state는 한 번만 등록한다. 다시
// 부르면(실패한 뒤도) InvalidArgument다 — 형식 테이블을 다시 읽으면 앞 등록에 건 형식 view·전역
// binding이 낡는다.
ROCKS_PRODUCTCOOKPROCESSORS_API Result<void>
RegisterProductCookProcessors(void* state, CookProcessorTable& table) noexcept;

// Sparks 클래스를 담는 처리기(레벨·프리팹)와 등록한 표에 클래스 쿠킹 공급을 건다. null이면
// 뗀다(공급이 없어지기 전에 뗀다). 쿠킹이 도는 동안에는 부르지 않는다. 공급은 다음 호출까지 산다.
//
// 사용 예:
//   SetProductScriptClassCookSource(cook, scripts.KeySource());
//   ... 쿠킹 ...
//   SetProductScriptClassCookSource(cook, nullptr);
ROCKS_PRODUCTCOOKPROCESSORS_API void
SetProductScriptClassCookSource(ProductCookProcessors& processors,
                                const ScriptClassCookSource* source) noexcept;

// 처리기와 플러그인 묶음이 기억한 TypeLease를 놓는다. 묶음이 TypeRegistry보다 오래 사는 호스트(쿠킹
// 명령)가 TypeRegistry를 없애기 전에 부른다.
ROCKS_PRODUCTCOOKPROCESSORS_API void
ReleaseProductCookTypes(ProductCookProcessors& processors) noexcept;

} // namespace rocks
