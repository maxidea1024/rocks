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

Result<void> GatherMaterialTranslation(Allocator& allocator,
                                       const MaterialTranslationGatherInputs& inputs,
                                       MaterialCookSources& sources,
                                       Array<material::MaterialStaticParameterValue>& statics,
                                       MaterialCookReferenceTables& references) noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)allocator;
    (void)inputs;
    (void)sources;
    (void)statics;
    (void)references;
    return Result<void>::Failure(ErrorCode::Unsupported);
#else
    if (inputs.gather == nullptr || inputs.catalog == nullptr || inputs.material == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
                    return Result<void>::Failure(pushed.Error());
                }
            }
        }
    }

    if (auto gathered = sources.Gather(gather, material.graph, extra.View()); !gathered) {
        return Result<void>::Failure(gathered.Error());
    }

    // 저장된 참조 필드는 함수가 바뀐 뒤 뒤처질 수 있어 표를 다시 만든다(12.8절 개정 178).
    if (auto collected = CollectMaterialReferenceTables(gather, inputs.asset, &sources, references);
        !collected) {
        return collected;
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
            return Result<void>::Failure(kept.Error());
        }
    }

    return Result<void>::Success();
#endif
}

} // namespace rocks::detail
