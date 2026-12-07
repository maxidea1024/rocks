#include "ProductAssetSetup.h"

#include <AnimationTools/AnimationTypeHooks.h>
#include <CurveAtlasTools/CurveAtlasTypeHooks.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Material/MaterialAssetHooks.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <MeshTools/MeshTypeHooks.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <TextureTools/TextureImport.h>

// 제품 명령 실행 파일의 에셋 처리기·타입 hook 묶음이다(Docs/Design/MeshAnimationAssets 13.1절 1).
namespace rocks {

Result<void> RegisterProductCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProductCookProcessors& processors = *static_cast<ProductCookProcessors*>(state);
    // 정적 메시 물리 쿠킹 형상은 실행 중 장면과 같은 프로젝트 물리 설정으로 굽는다(PhysicsModule
    // 7.1.30절 PH6e3c — 설정 부팅 실패·Physics 설정 없음은 기본값으로 굽지 않고 실패).
    if (auto set = ConfigureStaticMeshCookPhysics(processors.staticMesh, processors.settings);
        !set) {
        return set;
    }

    if (auto registered = RegisterTextureCookProcessors(&processors.texture, table); !registered) {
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

    if (auto registered = RegisterAnimationClipCookProcessors(&processors.animationClip, table);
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

    if (auto registered = RegisterCurveTableCookProcessor(&processors.curveTable, table);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterLevelCookProcessor(&processors.level, table); !registered) {
        return registered;
    }

    if (auto registered = RegisterPrefabCookProcessor(&processors.prefab, table); !registered) {
        return registered;
    }

    // 머티리얼: 형식 정의 사실(처리기는 프로필 형식을 이 표에서 고른다)과 실행 안 셰이더 묶음 표다.
    if (auto loaded =
            LoadMaterialCookFormats(processors.formats.GetAllocator(), processors.formats);
        !loaded) {
        return loaded;
    }

    processors.material.SetFormats(processors.formats.View());
    processors.material.SetBundleTable(&processors.bundles);
    if (!processors.binding) {
        auto binding = UniquePtr<MaterialCookRunBinding>::TryMake(
            processors.formats.GetAllocator(), MaterialCookShaderBundles(), &processors.bundles,
            &processors.rebuilder, processors.formats.View());
        if (!binding) {
            return Result<void>::Failure(binding.Error());
        }

        if (!binding.Value()->Bound()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        processors.binding = Move(binding.Value());
    }

    if (auto registered = RegisterMaterialCookProcessor(&processors.material, table); !registered) {
        return registered;
    }

    return RegisterMaterialInstanceCookProcessor(&processors.materialInstance, table);
}

Result<void> RegisterProductTypeHooks(void* state, AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    if (auto registered = RegisterTextureTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterAnimationTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterMeshTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    if (auto registered = RegisterCurveAtlasTypeHooks(state, table, tokens); !registered) {
        return registered;
    }

    // 머티리얼 빌드 의존·static 변형 색인 태그(MaterialSystem 12.11절 MS7c).
    if (auto registered = RegisterMaterialAssetHooks(table, tokens); !registered) {
        return registered;
    }

    auto level = RegisterLevelAssetHooks(table);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (auto pushed = tokens.TryPushBack(Move(level.Value())); !pushed) {
        return pushed;
    }

    auto prefab = RegisterPrefabAssetHooks(table);
    if (!prefab) {
        return Result<void>::Failure(prefab.Error());
    }

    return tokens.TryPushBack(Move(prefab.Value()));
}

} // namespace rocks
