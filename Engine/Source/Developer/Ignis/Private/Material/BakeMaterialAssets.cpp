#include "BakeMaterialAssets.h"

#include <AssetRuntime/OutermostPackage.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::bake_material {

AssetId ResolveBakeMeshMaterial(AssetId asset, MaterialDomain domain) noexcept {
    const bool isMesh = domain == MaterialDomain::Surface || domain == MaterialDomain::Volume;
    return isMesh ? asset : EngineDefaultSurfaceMaterialId;
}

Result<void> ListBakeMaterialAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle representative,
                                    const MaterialTranslationPrepared& prepared,
                                    Array<AssetId>& out) noexcept {
    // 준비한 것의 참조에는 부모가 없다.
    ObjectHandle current = representative;
    for (usize step = 0; step < MaxMaterialInstanceChain && !current.IsNull(); ++step) {
        auto id = OutermostPackageId(registry, access, current);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto pushed = out.TryPushBack(id.Value()); !pushed) {
            return pushed;
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            // 사슬의 끝인 Material이다.
            break;
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        current = value.Value()->parent.Handle();
    }

    const MaterialCookSources& sources = prepared.Sources();
    for (const MaterialCookReference& reference : sources.References()) {
        if (auto pushed = out.TryPushBack(reference.asset); !pushed) {
            return pushed;
        }
    }

    for (const AssetId& base : sources.BaseAssets()) {
        if (auto pushed = out.TryPushBack(base); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
