#include "MaterialCookLog.h"
#include "MaterialCookParameterTable.h"
#include "MaterialTranslationGather.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Material/FontPage.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialReferenceSync.h>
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

// 텍스처 slot 파라미터를 덮는 override의 종류다.
enum class TextureOverrideKind : uint8 {
    Texture,
    SparseVolume,
    Font
};

// overrides에서 origin 키의 쓸 수 있는 글꼴 페이지 텍스처다(없으면 null). 쓸 수 없는 페이지는
// 실행처럼 부모 값으로 내려간다.
Result<ObjectHandle> FontOverrideValue(const MaterialCookGatherContext& context,
                                       const MaterialInstance& instance,
                                       const material::IrParameterOrigin& origin,
                                       AssetId owner) noexcept {
    for (usize index = 0; index < instance.fontOverrides.Size(); ++index) {
        const FontParameterOverride& item = instance.fontOverrides[index];
        if (item.font.Handle().IsNull() ||
            material::CompareParameterKeyParts(item.key, owner, origin.parameterId, origin.scope,
                                               origin.layer, origin.callPath.View()) != 0) {
            continue;
        }

        auto page =
            ResolveFontPage(*context.registry, context.access, item.font.Handle(), item.page);
        if (!page) {
            return Result<ObjectHandle>::Failure(page.Error());
        }

        if (page.Value().issue == FontPageIssue::None) {
            return Result<ObjectHandle>::Success(page.Value().texture);
        }
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// 인스턴스 하나가 origin 파라미터를 덮은 텍스처다(없으면 null).
Result<ObjectHandle> InstanceOverride(const MaterialCookGatherContext& context,
                                      const MaterialInstance& instance,
                                      const material::IrParameterOrigin& origin, AssetId owner,
                                      TextureOverrideKind kind) noexcept {
    switch (kind) {
    case TextureOverrideKind::Texture:
        break;
    case TextureOverrideKind::SparseVolume:
        return Result<ObjectHandle>::Success(
            OverrideValue(instance.sparseVolumeTextureOverrides, origin, owner));
    case TextureOverrideKind::Font:
        return FontOverrideValue(context, instance, origin, owner);
    }

    return Result<ObjectHandle>::Success(OverrideValue(instance.textureOverrides, origin, owner));
}

// material부터 부모 쪽으로 origin 파라미터를 덮은 첫 텍스처다(없으면 null). 사슬은 앞서
// ResolveMaterialStaticVariantInputs가 확인했다.
Result<ObjectHandle> ChainOverride(const MaterialCookGatherContext& context, ObjectHandle material,
                                   ObjectHandle root, AssetId rootAsset,
                                   const material::IrParameterOrigin& origin,
                                   TextureOverrideKind kind) noexcept {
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
        auto texture = InstanceOverride(context, value, origin, owner, kind);
        if (!texture || !texture.Value().IsNull()) {
            return texture;
        }

        auto parent = FollowMaterialAsset(context.opener, value.parent.Handle());
        if (!parent) {
            return Result<ObjectHandle>::Failure(parent.Error());
        }

        current = parent.Value();
    }

    // 상한 안에 루트에 닿지 못했으면 런타임처럼 깨진 사슬이다(남은 override를 조용히 빼지 않는다).
    return current == root ? Result<ObjectHandle>::Success(ObjectHandle{})
                           : Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
}

// slot을 덮는 override의 종류다. 글꼴 파라미터의 slot은 보통 텍스처와 같으므로 노드를 본다.
Result<TextureOverrideKind> OverrideKind(const detail::ParameterTableInputs& inputs,
                                         const material::IrTexture& slot,
                                         const material::IrParameterOrigin& origin) noexcept {
    using KindResult = Result<TextureOverrideKind>;
    if (slot.kind == material::IrTextureKind::SparseVolumeTexture) {
        return KindResult::Success(TextureOverrideKind::SparseVolume);
    }

    // 글꼴이 없는 머티리얼은 표를 만들지 않는다.
    if (inputs.sources->Fonts().IsEmpty()) {
        return KindResult::Success(TextureOverrideKind::Texture);
    }

    SystemAllocator scratch;
    detail::ParameterTable table(scratch);
    if (auto added = table.AddOrigin(inputs, origin); !added) {
        return KindResult::Failure(added.Error());
    }

    return KindResult::Success(table.IsFont(table.IndexOf(inputs, origin))
                                   ? TextureOverrideKind::Font
                                   : TextureOverrideKind::Texture);
}

Result<void> AddUnique(ObjectHandle texture, Array<ObjectHandle>& out) noexcept {
    for (ObjectHandle existing : out) {
        if (existing == texture) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(texture);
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
        if (auto resolved = ResolveMaterialStaticVariantInputs(registry, context.access, material,
                                                               inputs, context.opener);
            !resolved) {
            return Result<bool>::Failure(resolved.Error());
        }
    } else {
        inputs.root = material;
    }

    Array<MaterialCookReference> extra(allocator);
    const Span<const material::MaterialLayerOverride> layers =
        inputs.overridesLayers ? inputs.layers.View()
                               : Span<const material::MaterialLayerOverride>();
    if (auto added = AddMaterialVariantReferences(layers, inputs.layerWeights.View(), extra);
        !added) {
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
    input.virtualTextures = sources.VirtualTextures();
    input.fonts = sources.Fonts();
    // 가상 텍스처를 쓸 수 있는 형식으로 번역한다. VirtualTextureFeatureSwitch가 데스크톱 형식과
    // 같은 쪽을 고른다.
    input.target.runtimeVirtualTextures = true;
    input.nodes = context.nodes;
    input.layerWeights = inputs.layerWeights.View();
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

    detail::ParameterTableInputs table;
    table.catalog = &catalog;
    table.root = &value.graph;
    table.rootAsset = rootAsset.Value();
    table.sources = &sources;
    for (const material::IrTexture& slot : translation.module.Textures()) {
        // 런타임 가상 텍스처는 텍스처 에셋이 아니다(UE GetUsedTextures도 넣지 않는다).
        if (slot.kind == material::IrTextureKind::RuntimeVirtualTexture) {
            continue;
        }

        ObjectHandle texture{};
        if (slot.source == material::IrTextureSource::Parameter) {
            if (const material::IrParameterOrigin* origin =
                    translation.module.FindParameterOrigin(slot.id)) {
                auto kind = OverrideKind(table, slot, *origin);
                if (!kind) {
                    return Result<bool>::Failure(kind.Error());
                }

                auto found = ChainOverride(context, material, inputs.root, rootAsset.Value(),
                                           *origin, kind.Value());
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
