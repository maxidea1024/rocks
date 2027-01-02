#include "CookTagDictionary.h"

#include <ProductCookProcessors/ProductCookProcessors.h>

#include <Hlod/HlodLayerAsset.generated.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>

// 제품 에셋 쿠킹 처리기 묶음이다(Docs/Design/MeshAnimationAssets 13.1절 1, RocksStrata 39장
// STD212).
namespace rocks {

namespace {

// 레벨 처리기에 지형 행 쿠커 둘을 건다(Docs/Design/Terrain 9.7.5절).
Result<void> AddTerrainLevelCookers(ProductCookProcessors& processors) noexcept {
    if (auto set = processors.terrainCollision.SetPhysicsSettings(
            processors.staticMesh.GetPhysicsSettings());
        !set) {
        return set;
    }

    if (auto added = processors.level.AddComponentDataCooker(GeneratedType<TerrainComponent>::Id(),
                                                             processors.terrainComponents);
        !added) {
        return added;
    }

    return processors.level.AddComponentDataCooker(GeneratedType<TerrainCollisionComponent>::Id(),
                                                   processors.terrainCollision);
}

// 레벨 처리기에 메시 컴포넌트의 행 쿠커를 건다(Docs/Design/EngineRuntime 46.6절).
Result<void> AddMeshLevelCookers(ProductCookProcessors& processors) noexcept {
    if (auto set = processors.splineMeshCollision.SetPhysicsSettings(
            processors.staticMesh.GetPhysicsSettings());
        !set) {
        return set;
    }

    return processors.level.AddComponentDataCooker(GeneratedType<SplineMeshComponent>::Id(),
                                                   processors.splineMeshCollision);
}

} // namespace

Result<void> RegisterProductCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProductCookProcessors& processors = *static_cast<ProductCookProcessors*>(state);
    if (processors.registered) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    processors.registered = true;
    // 정적 메시 물리 쿠킹 형상은 실행 중 장면과 같은 프로젝트 물리 설정으로 굽는다(PhysicsModule
    // 7.1.30절 PH6e3c — 설정 부팅 실패·Physics 설정 없음은 기본값으로 굽지 않고 실패).
    if (auto set = ConfigureStaticMeshCookPhysics(processors.staticMesh, processors.settings);
        !set) {
        return set;
    }

    if (auto set = ConfigurePhysicsAssetCookPhysics(processors.physicsAsset, processors.settings);
        !set) {
        return set;
    }

    // 레벨 navigation 데이터는 프로젝트 navigation 설정과 지문을 대조해 런타임에 버려질 것을
    // 알린다(Navigation 5.6절 NV5b2).
    if (auto set = ConfigureLevelCookNavigation(processors.level, processors.settings); !set) {
        return set;
    }

    if (auto registered = RegisterTextureCookProcessors(&processors.texture, table); !registered) {
        return registered;
    }

    if (auto registered =
            RegisterSparseVolumeTextureCookProcessor(&processors.sparseVolumeTexture, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterRenderTargetTextureCookProcessor(&processors.renderTargetTexture, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterRuntimeVirtualTextureCookProcessor(&processors.runtimeVirtualTexture, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterStaticMeshCookProcessors(&processors.staticMesh, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterSkeletalMeshCookProcessors(&processors.skeletalMesh, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterPhysicsAssetCookProcessor(&processors.physicsAsset, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAnimationClipCookProcessors(&processors.animationClip, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterAnimationCompositionCookProcessor(&processors.animationComposition, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAnimationBlendCookProcessor(&processors.animationBlend, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAnimationGraphCookProcessor(&processors.animationGraph, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterControlRigCookProcessor(&processors.controlRig, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterSoundClipCookProcessor(&processors.soundClip, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterSoundGraphCookProcessor(&processors.soundGraph, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterWaveTableBankCookProcessor(&processors.waveTableBank, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterWidgetAssetCookProcessor(&processors.widgetAsset, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterRichTextStyleSheetCookProcessor(&processors.richTextStyleSheet, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterCurveTableCookProcessor(&processors.curveTable, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterFontFaceCookProcessor(&processors.fontFace, table); !registered) {
        return registered;
    }

    if (auto registered = RegisterFontCookProcessor(&processors.font, table); !registered) {
        return registered;
    }

    if (auto registered = RegisterTextLibraryDataCookProcessor(&processors.textLibraryData, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterPlumeSystemCookProcessor(&processors.plumeSystem, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterPlumeEmitterCookProcessor(&processors.plumeEmitter, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterPlumeChannelCookProcessor(&processors.plumeChannel, table);
        !registered) {
        return registered;
    }

    table.SetScriptClassCookSource(&processors.scriptClasses);
    if (auto registered = RegisterLevelCookProcessor(&processors.level, table); !registered) {
        return registered;
    }

    if (auto registered = RegisterLevelHlodDataCookProcessor(&processors.levelHlodData, table);
        !registered) {
        return registered;
    }

    if (auto registered = table.Register(GeneratedType<HlodLayerAsset>::Id(), processors.toolInput);
        !registered) {
        return registered;
    }

    if (auto added = AddMeshLevelCookers(processors); !added) {
        return added;
    }

    if (auto added = AddTerrainLevelCookers(processors); !added) {
        return added;
    }

    if (auto registered =
            RegisterTerrainGrassTypeCookProcessor(&processors.terrainGrassType, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterPrefabCookProcessor(&processors.prefab, table); !registered) {
        return registered;
    }

    if (auto registered =
            RegisterLevelLightingDataCookProcessor(&processors.levelLightingData, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterGameFeatureDataCookProcessor(&processors.gameFeatureData, table);
        !registered) {
        return registered;
    }

    // 배치가 없는 호스트에서는 능력, 능력 효과, 태그 효과 테이블, 능력 입력 표, 연출을 쿠킹하려 할
    // 때 처리기가 이유를 남긴다.
    if (processors.layout != nullptr) {
        auto built = BuildCookTagDictionary(processors.formats.GetAllocator(), *processors.layout,
                                            processors.tags);
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        const tags::TagDictionary* const dictionary = built.Value() ? &processors.tags : nullptr;
        processors.abilityEffect.SetTags(dictionary);
        processors.tagEffectTable.SetTags(dictionary);
        processors.abilityDefinition.SetTags(dictionary);
        processors.abilityInputMap.SetTags(dictionary);
        processors.abilityKit.SetTags(dictionary);
        processors.abilityCue.SetTags(dictionary);
    }

    if (auto registered = RegisterAbilityEffectCookProcessor(&processors.abilityEffect, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterTagEffectTableCookProcessor(&processors.tagEffectTable, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterAbilityDefinitionCookProcessor(&processors.abilityDefinition, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAbilityInputMapCookProcessor(&processors.abilityInputMap, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAbilityKitCookProcessor(&processors.abilityKit, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterAbilityCueCookProcessor(&processors.abilityCue, table);
        !registered) {
        return registered;
    }

    // 레벨 쿠킹이 prefab 배치 기록을 쿠킹 prefab에 맞춘다(처리기 상태 — 등록이 한 번뿐이라 한 번
    // 건다).
    if (auto linked = RegisterPrefabPlacementCooker(processors.level, processors.prefab); !linked) {
        return linked;
    }

    // 머티리얼: 형식 정의 사실(처리기는 프로필 형식을 이 테이블에서 고른다)과 실행 안 셰이더 묶음
    // 테이블이다.
    if (auto loaded =
            LoadMaterialCookFormats(processors.formats.GetAllocator(), processors.formats);
        !loaded) {
        return loaded;
    }

    processors.material.SetFormats(processors.formats.View());
    processors.material.SetBundleTable(&processors.bundles);
    if (auto registered = RegisterMaterialCookProcessor(&processors.material, table); !registered) {
        return registered;
    }

    if (auto registered =
            RegisterMaterialInstanceCookProcessor(&processors.materialInstance, table);
        !registered) {
        return registered;
    }

    if (auto registered =
            RegisterMaterialFunctionCookProcessor(&processors.materialFunction, table);
        !registered) {
        return registered;
    }

    if (auto registered = table.AddDerivedGenerator(processors.terrainCombination); !registered) {
        return registered;
    }

    if (auto registered = table.AddDerivedGenerator(processors.terrainLayerPreview); !registered) {
        return registered;
    }

    if (auto registered = table.AddDerivedGenerator(processors.plumeStaticSwitch); !registered) {
        return registered;
    }

    return table.AddDerivedGenerator(processors.terrainPolyte,
                                     &TerrainPolyteGenerator::IsCookedFor);
}

void SetProductScriptClassCookSource(ProductCookProcessors& processors,
                                     const ScriptClassCookSource* source) noexcept {
    processors.scriptClasses.Set(source);
    processors.level.SetScriptClassCookSource(source);
    processors.prefab.SetScriptClassCookSource(source);
}

void ReleaseProductCookTypes(ProductCookProcessors& processors) noexcept {
    processors.prefab.ReleaseTypes();
    for (const UniquePtr<PluginCookProcessorSet>& set : processors.pluginSets) {
        set->ReleaseTypes();
    }
}

} // namespace rocks
