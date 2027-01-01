#include "MaterialTranslationGather.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks {

MaterialTranslationPrepared::MaterialTranslationPrepared(Allocator& allocator) noexcept
    : allocator_(&allocator), variant_(allocator), sources_(allocator), statics_(allocator),
      references_(allocator) {
}

MaterialTranslationPrepared::~MaterialTranslationPrepared() = default;

void MaterialTranslationPrepared::Clear() noexcept {
    instance_ = false;
    root_ = nullptr;
    rootObject_ = {};
    borrow_ = Borrow<Material>();
    rootId_ = AssetId{};
    statics_.Clear();
}

const material::MaterialTraitsDesc& MaterialTranslationPrepared::Traits() const noexcept {
    return instance_ || root_ == nullptr ? variant_.traits : root_->traits;
}

Span<const material::MaterialLayerOverride> MaterialTranslationPrepared::Layers() const noexcept {
    return OverridesLayers() ? variant_.layers.View()
                             : Span<const material::MaterialLayerOverride>();
}

Span<const material::MaterialStaticLayerWeight>
MaterialTranslationPrepared::LayerWeights() const noexcept {
    return instance_ ? variant_.layerWeights.View()
                     : Span<const material::MaterialStaticLayerWeight>();
}

Result<void> MaterialTranslationPrepared::Prepare(const MaterialCookGatherContext& context,
                                                  const MaterialCookCatalog& catalog,
                                                  ObjectHandle asset) noexcept {
    Clear();
#if !ROCKS_WITH_EDITOR_DATA
    (void)context;
    (void)catalog;
    (void)asset;
    return Result<void>::Failure(ErrorCode::Unsupported);
#else
    if (context.registry == nullptr || context.opener == nullptr || asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    auto type = registry.AcquireType(context.access, asset);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // 대표 에셋은 Material 또는 MaterialInstance다(쿠킹 처리기와 같은 판정 — 12.9절 MS6b 8항).
    ObjectHandle root = asset;
    if (type.Value().IsA(TypeIdOf<MaterialInstance>())) {
        if (auto resolved = ResolveMaterialStaticVariantInputs(registry, context.access, asset,
                                                               variant_, context.opener);
            !resolved) {
            return resolved;
        }

        instance_ = true;
        root = variant_.root;
        if (auto copied = statics_.TryAppend(variant_.statics.View()); !copied) {
            return copied;
        }
    } else if (!type.Value().IsA(TypeIdOf<Material>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto rootId = detail::MaterialPackageAssetId(registry, context.access, root);
    if (!rootId) {
        return Result<void>::Failure(rootId.Error());
    }

    auto borrowed = registry.Resolve<Material>(context.access, root);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const detail::MaterialTranslationGatherInputs inputs{
        &context,       &catalog,       asset, instance_ ? &variant_ : nullptr,
        rootId.Value(), pointer.Value()};
    if (auto gathered =
            detail::GatherMaterialTranslation(*allocator_, inputs, sources_, statics_, references_);
        !gathered) {
        Clear();
        return gathered;
    }

    borrow_ = Move(borrowed.Value());
    root_ = pointer.Value();
    rootObject_ = root;
    rootId_ = rootId.Value();
    return Result<void>::Success();
#endif
}

#if ROCKS_WITH_EDITOR_DATA
material::MaterialTranslationInput MaterialTranslationPrepared::Input(
    const MaterialCookCatalog& catalog, NamePool& names,
    const material::MaterialAttributeTable* attributes,
    const material::MaterialTranslationTarget& target) const noexcept {
    return InputWithTraits(Traits(), catalog, names, attributes, target);
}

material::MaterialTranslationInput MaterialTranslationPrepared::InputWithTraits(
    const material::MaterialTraitsDesc& traits, const MaterialCookCatalog& catalog, NamePool& names,
    const material::MaterialAttributeTable* attributes,
    const material::MaterialTranslationTarget& target) const noexcept {
    // 쿠킹 처리기 TranslateValue와 같은 칸이다(12.8절 MS3d3 4단계).
    material::MaterialTranslationInput input{root_->graph,
                                             catalog.Catalog(),
                                             names,
                                             traits,
                                             rootId_.value,
                                             target,
                                             statics_.View(),
                                             sources_.Collections(),
                                             sources_.Textures(),
                                             attributes,
                                             &sources_};
    input.layers = Layers();
    input.overridesLayers = OverridesLayers();
    input.layerWeights = LayerWeights();
    input.nodes = &catalog.Nodes();
    input.sparseVolumeTextures = sources_.SparseVolumeTextures();
    input.virtualTextures = sources_.VirtualTextures();
    input.fonts = sources_.Fonts();
    return input;
}

Result<ContentHash> MaterialTranslationPrepared::TranslationKey(
    ObjectRegistry& registry, const ObjectAccessContext& access, const MaterialCookCatalog& catalog,
    const material::MaterialAttributeTable* attributes,
    const material::MaterialTranslationTarget& target, Guid projectGeneration) const noexcept {
    if (root_ == nullptr) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    // 쿠킹 처리기 TranslateTarget과 같은 키 칸이다(변형도 Material 타입 — 번역 값은 에셋과 무관).
    MaterialTranslationKeyDesc desc;
    desc.catalog = &catalog;
    desc.registry = &registry;
    desc.access = access;
    desc.assetType = TypeIdOf<Material>();
    desc.root = &root_->graph;
    desc.traits = &Traits();
    desc.statics = statics_.View();
    desc.layers = Layers();
    desc.overridesLayers = OverridesLayers();
    desc.layerWeights = LayerWeights();
    desc.target = target;
    desc.sources = &sources_;
    desc.attributes = attributes;
    desc.projectGeneration = projectGeneration;
    return ComputeMaterialTranslationKey(desc);
}

MaterialTranslationLinkInputs
MaterialTranslationPrepared::LinkInputs(const MaterialCookCatalog& catalog,
                                        AssetId asset) const noexcept {
    MaterialTranslationLinkInputs inputs;
    inputs.catalog = &catalog.Catalog();
    inputs.root = root_ != nullptr ? &root_->graph : nullptr;
    inputs.rootAsset = rootId_;
    inputs.sources = &sources_;
    inputs.references = &references_.all;
    inputs.asset = asset;
    return inputs;
}
#endif

} // namespace rocks
