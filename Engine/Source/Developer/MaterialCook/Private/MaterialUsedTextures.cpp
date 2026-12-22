#include "MaterialCookLog.h"
#include "MaterialTranslationGather.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialUsedTextures.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/ParameterKey.h>

// 머티리얼이 쓰는 텍스처 모으기다(Docs/Design/MeshEditor 8.7.1절 4).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using material::MaterialAssetReferenceRole;

// 모은 참조에서 텍스처 asset의 handle이다(열지 못했으면 null).
ObjectHandle TextureHandle(const MaterialCookSources& sources, Guid asset) noexcept {
    for (const MaterialCookReference& reference : sources.References()) {
        const bool texture = reference.role == MaterialAssetReferenceRole::Texture ||
                             reference.role == MaterialAssetReferenceRole::CurveAtlas ||
                             reference.role == MaterialAssetReferenceRole::SparseVolumeTexture;
        if (texture && reference.asset.value == asset && !reference.object.IsNull()) {
            return reference.object;
        }
    }

    return ObjectHandle{};
}

// overrides에서 origin 키의 null 아닌 값이다(없으면 null).
template <typename Overrides>
ObjectHandle OverrideValue(const Overrides& overrides, const material::IrParameterOrigin& origin,
                           AssetId owner) noexcept {
    for (usize index = 0; index < overrides.Size(); ++index) {
        const auto& item = overrides[index];
        // 값이 없는 override는 부모 값으로 내려간다(UE IsValidParameterValue).
        if (!item.value.Handle().IsNull() &&
            material::CompareParameterKeyParts(item.key, owner, origin.parameterId, origin.scope,
                                               origin.layer, origin.callPath.View()) == 0) {
            return item.value.Handle();
        }
    }

    return ObjectHandle{};
}

// material부터 부모 쪽으로 origin 파라미터를 덮은 첫 텍스처다(없으면 null). 사슬은 앞서
// ResolveMaterialStaticVariantInputs가 확인했다.
Result<ObjectHandle> ChainOverride(const MaterialCookGatherContext& context, ObjectHandle material,
                                   ObjectHandle root, AssetId rootAsset,
                                   const material::IrParameterOrigin& origin,
                                   bool sparseVolume) noexcept {
    // 루트 그래프 출처는 소유가 null이다.
    const AssetId owner = origin.owner == Guid{} ? rootAsset : AssetId{origin.owner};
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain && current != root; ++step) {
        auto borrow = context.registry->Resolve<MaterialInstance>(context.access, current);
        auto instance =
            borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
        if (!instance) {
            return Result<ObjectHandle>::Failure(instance.Error());
        }

        const MaterialInstance& value = *instance.Value();
        const ObjectHandle texture =
            sparseVolume ? OverrideValue(value.sparseVolumeTextureOverrides, origin, owner)
                         : OverrideValue(value.textureOverrides, origin, owner);
        if (!texture.IsNull()) {
            return Result<ObjectHandle>::Success(texture);
        }

        current = value.parent.Handle();
    }

    // 상한 안에 루트에 닿지 못했으면 런타임처럼 깨진 사슬이다(남은 override를 조용히 빼지 않는다).
    return current == root ? Result<ObjectHandle>::Success(ObjectHandle{})
                           : Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
}

// 번역할 수 있는 모양인지다: 머티리얼 domain이고 주 그래프에 출력 노드가 있다. 새로 만든 빈
// 머티리얼은 아니다(TranslateMaterial은 이것과 내부 오류를 같은 InvalidArgument로 준다).
bool HasMaterialOutput(const nodegraph::GraphDocument& document, const NamePool& names) noexcept {
    auto domain = names.TryFind(material::MaterialDomainName);
    auto output = names.TryFind(material::MaterialOutputNodeTypeName);
    if (!domain || !output || !(document.domain == domain.Value())) {
        return false;
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id != document.mainGraph) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == output.Value()) {
                return true;
            }
        }
    }

    return false;
}

Result<void> AddUnique(ObjectHandle texture, Array<ObjectHandle>& out) noexcept {
    for (ObjectHandle existing : out) {
        if (existing == texture) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(texture);
}

// 레이어 함수도 여는 추가 참조다(인스턴스가 덮은 레이어는 루트 그래프에 없다).
Result<void> LayerReferences(const MaterialStaticVariantInputs& inputs,
                             Array<MaterialCookReference>& out) noexcept {
    if (!inputs.overridesLayers) {
        return Result<void>::Success();
    }

    for (const material::MaterialLayerOverride& layer : inputs.layers) {
        const Guid functions[] = {layer.layer, layer.blend};
        for (const Guid function : functions) {
            if (function == Guid{}) {
                continue;
            }

            if (auto pushed = out.TryPushBack(MaterialCookReference{
                    MaterialAssetReferenceRole::Function, AssetId{function}, {}});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> Collect(const MaterialCookGatherContext& context,
                     const material::MaterialNodeCatalog& catalog, ObjectHandle material,
                     const material::MaterialAttributeTable* attributes,
                     Array<ObjectHandle>& out) noexcept {
    ObjectRegistry& registry = *context.registry;
    Allocator& allocator = out.GetAllocator();
    MaterialStaticVariantInputs inputs(allocator);
    auto type = registry.AcquireType(context.access, material);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    const bool instance = type.Value().IsA(TypeIdOf<MaterialInstance>());
    if (instance) {
        if (auto resolved =
                ResolveMaterialStaticVariantInputs(registry, context.access, material, inputs);
            !resolved) {
            return Result<bool>::Failure(resolved.Error());
        }
    } else {
        inputs.root = material;
    }

    Array<MaterialCookReference> extra(allocator);
    if (auto added = LayerReferences(inputs, extra); !added) {
        return Result<bool>::Failure(added.Error());
    }

    auto borrow = registry.Resolve<Material>(context.access, inputs.root);
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    // Asset::Id()는 불러온 에셋에만 있다. 방금 만든 머티리얼도 맞도록 쿠킹처럼 패키지에 묻는다.
    auto rootAsset = detail::MaterialPackageAssetId(registry, context.access, inputs.root);
    if (!rootAsset) {
        return Result<bool>::Failure(rootAsset.Error());
    }

    const Material& value = *root.Value();
    if (!HasMaterialOutput(value.graph, *registry.Names())) {
        return Result<bool>::Success(false);
    }

    MaterialCookSources sources(allocator);
    if (auto gathered = sources.Gather(context, value.graph, extra.View()); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    material::MaterialTranslationInput input{value.graph, catalog, *registry.Names(),
                                             instance ? inputs.traits : value.traits,
                                             rootAsset.Value().value};
    input.staticParameters = inputs.statics.View();
    input.collections = sources.Collections();
    input.textures = sources.Textures();
    input.attributes = attributes;
    input.sources = &sources;
    input.sparseVolumeTextures = sources.SparseVolumeTextures();
    if (inputs.overridesLayers) {
        input.layers = inputs.layers.View();
        input.overridesLayers = true;
    }

    material::MaterialTranslation translation(allocator);
    if (auto translated = material::TranslateMaterial(allocator, input, translation); !translated) {
        return Result<bool>::Failure(translated.Error());
    }

    if (!translation.succeeded) {
        // 그래프 오류의 내용은 머티리얼 편집기·쿠킹이 알린다.
        Log::Debug(LogMaterialCook,
                   "The textures of material {Asset} are not listed: its graph has {Count} "
                   "translation diagnostics",
                   rootAsset.Value(), static_cast<uint64>(translation.diagnostics.items.Size()));
        return Result<bool>::Success(false);
    }

    for (const material::IrTexture& slot : translation.module.Textures()) {
        ObjectHandle texture{};
        if (slot.source == material::IrTextureSource::Parameter) {
            if (const material::IrParameterOrigin* origin =
                    translation.module.FindParameterOrigin(slot.id)) {
                auto found =
                    ChainOverride(context, material, inputs.root, rootAsset.Value(), *origin,
                                  slot.kind == material::IrTextureKind::SparseVolumeTexture);
                if (!found) {
                    return Result<bool>::Failure(found.Error());
                }

                texture = found.Value();
            }
        }

        if (texture.IsNull()) {
            texture = TextureHandle(sources, slot.defaultAsset);
        }

        // 열지 못한 텍스처를 쓰는 그래프는 번역 오류라 여기에 오지 않는다.
        if (texture.IsNull()) {
            continue;
        }

        if (auto added = AddUnique(texture, out); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace
#endif

Result<bool>
CollectMaterialUsedTextures(const MaterialCookGatherContext& context,
                            const material::MaterialNodeCatalog& catalog, ObjectHandle material,
                            Array<ObjectHandle>& out,
                            const material::MaterialAttributeTable* attributes) noexcept {
    out.Clear();
#if ROCKS_WITH_EDITOR_DATA
    if (context.registry == nullptr || context.opener == nullptr || material.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto collected = Collect(context, catalog, material, attributes, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
#else
    (void)context;
    (void)catalog;
    (void)material;
    (void)attributes;
    return Result<bool>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
