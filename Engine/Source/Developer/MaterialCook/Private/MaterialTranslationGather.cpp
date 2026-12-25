#include "MaterialTranslationGather.h"

#include "MaterialCookParameterTable.h"

#include <Base/Compiler.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <Object/ObjectRegistry.h>

namespace rocks::detail {

Result<AssetId> MaterialPackageAssetId(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    auto pointer = package.Value().Get();
    if (!pointer) {
        return Result<AssetId>::Failure(pointer.Error());
    }

    return Result<AssetId>::Success(pointer.Value()->Id());
}

Result<bool> GatherMaterialTranslation(Allocator& allocator,
                                       const MaterialTranslationGatherInputs& inputs,
                                       MaterialCookSources& sources,
                                       Array<material::MaterialStaticParameterValue>& statics,
                                       AssetId& missing) noexcept {
    missing = AssetId{};
#if !ROCKS_WITH_EDITOR_DATA
    (void)allocator;
    (void)inputs;
    (void)sources;
    (void)statics;
    return Result<bool>::Failure(ErrorCode::Unsupported);
#else
    if (inputs.gather == nullptr || inputs.catalog == nullptr || inputs.material == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const MaterialCookGatherContext& gather = *inputs.gather;
    const Material& material = *inputs.material;

    // 변형 유효 레이어 스택의 함수도 연다(루트 기본 목록과 다를 때만 — 12.10절 MS7a 3·4항).
    Array<MaterialCookReference> extra(allocator);
    if (inputs.variant != nullptr && inputs.variant->overridesLayers) {
        for (const material::MaterialLayerOverride& layer : inputs.variant->layers) {
            const Guid functions[] = {layer.layer, layer.blend};
            for (const Guid function : functions) {
                if (function == Guid{}) {
                    continue;
                }

                if (auto pushed = extra.TryPushBack(MaterialCookReference{
                        material::MaterialAssetReferenceRole::Function, AssetId{function}, {}});
                    !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }
            }
        }
    }

    if (auto gathered = sources.Gather(gather, material.graph, extra.View()); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    // 변형은 인스턴스 번호 공간(루트 표 ++ 사슬 레이어 표 — 12.10절 MS7a 5항)으로 대조한다.
    auto inSync = inputs.variant != nullptr
                      ? MaterialInstanceReferencesInSync(gather, inputs.asset, sources, missing)
                      : MaterialReferencesInSync(gather, inputs.asset, sources, missing);
    if (!inSync) {
        return Result<bool>::Failure(inSync.Error());
    }

    if (!inSync.Value()) {
        return Result<bool>::Success(false);
    }

    // 변형 static 값은 루트 기본값과 다른 것만 번역 입력이다(12.9절 MS6b 3항).
    if (!statics.IsEmpty()) {
        const ParameterTableInputs table{&inputs.catalog->Catalog(), &material.graph, inputs.root,
                                         &sources};
        ParameterTable scan(allocator);
        // 읽지 못하는 파라미터 노드가 있으면(InvalidArgument) 줄이지 않는다. 쿠킹은 파라미터
        // 표에서, 번역은 그 노드에서 진단한다. 편집기의 파라미터 목록은 그런 그래프에서도 나와야
        // 한다.
        if (auto kept = scan.KeepChangedStatics(table, statics);
            !kept && kept.Error() != ErrorCode::InvalidArgument) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    return Result<bool>::Success(true);
#endif
}

} // namespace rocks::detail
