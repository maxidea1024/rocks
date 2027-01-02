#include <ProductAssetHooks/ProductAssetHooks.h>

#include <AbilitiesCook/AbilityCueTypeHooks.h>
#include <Ai/Blackboard/BlackboardAssetHooks.h>
#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AudioAssets/WaveTableBankAssetHooks.h>
#include <ControlRigTools/ControlRigTypeHooks.h>
#include <Core/Module/ModuleEntry.h>
#include <CurveAssetTools/CurveAssetTypeHooks.h>
#include <CurveAtlasTools/CurveAtlasTypeHooks.h>
#include <Font/FontAssetHooks.h>
#include <FontTools/FontTypeHooks.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelHlodDataCook.h>
#include <Material/MaterialAssetHooks.h>
#include <MeshComponentCook/SkeletalMeshSlotTags.h>
#include <MeshComponentCook/SplineMeshAssetTags.h>
#include <MeshTools/MeshTypeHooks.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <PrefabEditor/PrefabPlacementEntityValues.h>
#include <PrefabEditor/PrefabPlacementRecordTags.h>
#include <PrefabEditor/PrefabPlacementSoftValues.h>
#include <PrefabEditor/PrefabPlacementTypes.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TerrainTools/World/TerrainLevelTags.h>
#include <TextureTools/TextureImport.h>

// 제품 에셋 타입 hook 묶음이다(Docs/Design/RocksStrata 22장 STD42 — Programs/Commandlet에서 옮김).
namespace rocks {

Result<void> RegisterProductTypeHooks(void* state, AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    if (auto registered = RegisterTextureTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterAnimationTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 애니메이션 그래프 빌드 의존(AnimationGraph 13.10절 — 클립의 가산 종류, 블렌드의 축 수).
    if (auto registered = RegisterAnimationGraphTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 컨트롤 rig의 빌드 의존(Docs/Design/ControlRig 16.7절 — 함수를 가져오는 rig).
    if (auto registered = RegisterControlRigTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterMeshTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 읽지 않은 글꼴로 쓴 월드 글자의 크기(Docs/Design/Font 18.5절 — 레벨 저장).
    if (auto registered = RegisterFontTypeHooks(table, tokens); !registered) {
        return registered;
    }

    // 읽지 않은 커브로 크기가 정해지는 머티리얼 빌보드(Docs/Design/EngineRuntime 48.4절 — 레벨
    // 저장).
    if (auto registered = RegisterCurveAssetTypeHooks(table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterCurveAtlasTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 글꼴 빌드 의존(MaterialSystem 6.15절 — 머티리얼이 읽는 페이지 텍스처).
    if (auto registered = RegisterFontAssetHooks(table, tokens); !registered) {
        return registered;
    }

    // 머티리얼 빌드 의존·static 변형 색인 태그(MaterialSystem 12.11절 MS7c).
    if (auto registered = RegisterMaterialAssetHooks(table, tokens); !registered) {
        return registered;
    }

    // SoundGraph·Patch 빌드 의존(AudioSystem 3.57.46절 — 부르는 Patch).
    if (auto registered = RegisterSoundGraphAssetHooks(table, tokens); !registered) {
        return registered;
    }

    // Plume 시스템·이미터·스크립트 빌드 의존(Plume 8.22.12절 PU5h3b2 — 부르는 스크립트).
    if (auto registered = RegisterPlumeAssetHooks(table, tokens); !registered) {
        return registered;
    }

    // WaveTable bank 빌드 의존(AudioSystem 3.57.47절 — 굽는 곡선 에셋).
    if (auto registered = RegisterWaveTableBankAssetHooks(table, tokens); !registered) {
        return registered;
    }

    // 레벨 조명 자료의 atlas 텍스처 역할 태그(Docs/Design/Ignis 14.6.9절 IG1c2).
    if (auto registered = RegisterLevelLightingDataTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 연출 에셋이 맡은 태그(Docs/Design/Abilities 8.5절).
    if (auto registered = RegisterAbilityCueTypeHooks(table, tokens); !registered) {
        return registered;
    }

    // 새 blackboard의 자기 Actor key(Docs/Design/RocksStrata 33.12절 16).
    if (auto registered = RegisterBlackboardAssetHooks(table, tokens); !registered) {
        return registered;
    }

    auto level = RegisterLevelAssetHooks(table);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(level.Value())); !pushed) {
        return pushed;
    }

    // HLOD 자료가 가리키는 HLOD 레벨의 태그(Docs/Design/Hlod 5.5절).
    auto levelHlod = RegisterLevelHlodDataHooks(table);
    if (!levelHlod) {
        return Result<void>::Failure(levelHlod.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(levelHlod.Value())); !pushed) {
        return pushed;
    }

    auto prefab = RegisterPrefabAssetHooks(table);
    if (!prefab) {
        return Result<void>::Failure(prefab.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(prefab.Value())); !pushed) {
        return pushed;
    }

    // 레벨 복제의 프리팹 배치 다시 매기기(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
    auto placement = RegisterPrefabPlacementRemap(table);
    if (!placement) {
        return Result<void>::Failure(placement.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(placement.Value())); !pushed) {
        return pushed;
    }

    // 레벨 저장·쿠킹의 프리팹 배치 override Soft 값(Docs/Design/Prefab/
    // 28-Pf7gOverrideMigration.ko.md 16.36.3절 N3).
    auto soft = RegisterPrefabPlacementSoftValues(table);
    if (!soft) {
        return Result<void>::Failure(soft.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(soft.Value())); !pushed) {
        return pushed;
    }

    // 레벨 저장의 프리팹 배치 override 기록의 색인 태그(Docs/Design/Prefab 16.44절).
    auto records = RegisterPrefabPlacementRecordTags(table);
    if (!records) {
        return Result<void>::Failure(records.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(records.Value())); !pushed) {
        return pushed;
    }

    // 레벨 저장·쿠킹의 프리팹 배치 override Entity 값(다른 Level 값의 entityLevels 행 — Docs/
    // Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4).
    auto entities = RegisterPrefabPlacementEntityValues(table);
    if (!entities) {
        return Result<void>::Failure(entities.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(entities.Value())); !pushed) {
        return pushed;
    }

    // 레벨 저장의 프리팹 배치 추가 노드 타입(레벨 쿠킹 키 — Docs/Design/Prefab/29-Pf8Cook.ko.md
    // 16.37.3절 B5).
    auto types = RegisterPrefabPlacementTypes(table);
    if (!types) {
        return Result<void>::Failure(types.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(types.Value())); !pushed) {
        return pushed;
    }

    // layer info의 칠 layer 이름 태그(Docs/Design/Terrain 8.10.4절).
    if (auto layers = RegisterTerrainLayerInfoTags(table, tokens); !layers) {
        return layers;
    }

    // 스플라인 메시로 놓은 메시와 머티리얼의 태그(머티리얼 쿠킹의 SplineMesh 정점 입력 —
    // Docs/Design/Renderer 56.8절).
    if (auto spline = RegisterSplineMeshAssetTags(table, tokens); !spline) {
        return spline;
    }

    // 레벨과 prefab이 보이는 애니메이션 슬롯의 이름(Docs/Design/AnimationComposition 13.17.5절).
    if (auto slots = RegisterSkeletalMeshSlotTags(table, tokens); !slots) {
        return slots;
    }

    // 레벨 저장의 지형 머티리얼 태그(머티리얼 쿠킹의 지형 정점 입력 —
    // Docs/Design/Terrain 3.10.4절).
    return RegisterTerrainLevelTags(table, tokens);
}

} // namespace rocks

// ProductAssetHooks 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ProductAssetHooks)
