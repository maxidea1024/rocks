#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceSettings.h"

#include "MaterialInstanceAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialLightBakeResolve.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <Material/MaterialPostProcessResolution.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/ToonProfile.generated.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReference;

constexpr StringView InstanceSettingFields[] = {
    "parent",
    "overridePhysicalMaterial",
    "physicalMaterial",
    "traitOverrides",
    "lightBakeOverrides",
    "overrideVirtualizedGeometry",
    "virtualizedGeometryOverride",
    "overrideSubsurfaceProfile",
    "subsurfaceProfileOverride",
    "overrideSpecularProfile",
    "specularProfileOverride",
    "overrideToonProfile",
    "toonProfileOverride",
    "preview",
};

// 덮는 속성마다 visit(켜고 끔, 값, 물려받은 값, override)를 부른다. object와 inherited는 같은
// 형이다.
template <typename Object, typename Traits, typename LightBake, typename Visit>
void VisitSettings(Object& object, const MaterialInstanceObject& inherited, Traits& traits,
                   LightBake& light, Visit&& visit) noexcept {
    visit(object.overrideCastShadowAsMasked, object.castShadowAsMasked,
          inherited.castShadowAsMasked, light.castShadowAsMasked);
    visit(object.overrideEmissiveBoost, object.emissiveBoost, inherited.emissiveBoost,
          light.emissiveBoost);
    visit(object.overrideDiffuseBoost, object.diffuseBoost, inherited.diffuseBoost,
          light.diffuseBoost);
    visit(object.overrideExportResolutionScale, object.exportResolutionScale,
          inherited.exportResolutionScale, light.exportResolutionScale);
    visit(object.overrideRefractionDepthBias, object.refractionDepthBias,
          inherited.refractionDepthBias, traits.refractionDepthBias);
    visit(object.overrideOpacityMaskClipValue, object.opacityMaskClipValue,
          inherited.opacityMaskClipValue, traits.opacityMaskClipValue);
    visit(object.overrideBlendMode, object.blendMode, inherited.blendMode, traits.blendMode);
    visit(object.overrideShadingModel, object.shadingModel, inherited.shadingModel,
          traits.shadingModel);
    visit(object.overrideTwoSided, object.twoSided, inherited.twoSided, traits.twoSided);
    visit(object.overrideThinSurface, object.thinSurface, inherited.thinSurface,
          traits.thinSurface);
    visit(object.overrideDitheredLodTransition, object.ditheredLodTransition,
          inherited.ditheredLodTransition, traits.ditheredLodTransition);
    visit(object.overrideOutputTranslucentVelocity, object.outputTranslucentVelocity,
          inherited.outputTranslucentVelocity, traits.outputTranslucentVelocity);
    visit(object.overrideHasPixelAnimation, object.hasPixelAnimation, inherited.hasPixelAnimation,
          traits.hasPixelAnimation);
    visit(object.overrideEnableTessellation, object.enableTessellation,
          inherited.enableTessellation, traits.enableTessellation);
    visit(object.overrideDisplacementMagnitude, object.displacementMagnitude,
          inherited.displacementMagnitude, traits.displacementMagnitude);
    visit(object.overrideDisplacementCenter, object.displacementCenter,
          inherited.displacementCenter, traits.displacementCenter);
    visit(object.overrideEnableDisplacementFade, object.enableDisplacementFade,
          inherited.enableDisplacementFade, traits.enableDisplacementFade);
    visit(object.overrideDisplacementFadeStartSizePixels, object.displacementFadeStartSizePixels,
          inherited.displacementFadeStartSizePixels, traits.displacementFadeStartSizePixels);
    visit(object.overrideDisplacementFadeEndSizePixels, object.displacementFadeEndSizePixels,
          inherited.displacementFadeEndSizePixels, traits.displacementFadeEndSizePixels);
    visit(object.overrideMaxWorldPositionOffset, object.maxWorldPositionOffset,
          inherited.maxWorldPositionOffset, traits.maxWorldPositionOffset);
    visit(object.overrideCastDynamicShadowAsMasked, object.castDynamicShadowAsMasked,
          inherited.castDynamicShadowAsMasked, traits.castDynamicShadowAsMasked);
    visit(object.overrideSurfaceCacheSharing, object.surfaceCacheSharing,
          inherited.surfaceCacheSharing, traits.surfaceCacheSharing);
    visit(object.overrideBlendableLocation, object.blendableLocation, inherited.blendableLocation,
          traits.blendableLocation);
    visit(object.overrideBlendablePriority, object.blendablePriority, inherited.blendablePriority,
          traits.blendablePriority);
}

// 부모의 유효 trait을 out의 값으로 옮긴다.
void CopyTraits(const material::MaterialTraitsDesc& traits, MaterialInstanceObject& out) noexcept {
    out.refractionDepthBias = traits.refractionDepthBias;
    out.opacityMaskClipValue = traits.opacityMaskClipValue;
    out.blendMode = traits.blendMode;
    out.shadingModel = traits.shadingModel;
    out.twoSided = traits.twoSided;
    out.thinSurface = traits.thinSurface;
    out.ditheredLodTransition = traits.ditheredLodTransition;
    out.outputTranslucentVelocity = traits.outputTranslucentVelocity;
    out.hasPixelAnimation = traits.hasPixelAnimation;
    out.enableTessellation = traits.displacement.enableTessellation;
    out.displacementMagnitude = traits.displacement.magnitude;
    out.displacementCenter = traits.displacement.center;
    out.enableDisplacementFade = traits.displacement.enableFade;
    out.displacementFadeStartSizePixels = traits.displacement.fadeStartSizePixels;
    out.displacementFadeEndSizePixels = traits.displacement.fadeEndSizePixels;
    out.maxWorldPositionOffset = traits.maxWorldPositionOffset;
    out.castDynamicShadowAsMasked = traits.castDynamicShadowAsMasked;
    out.surfaceCacheSharing = traits.surfaceCacheSharing;
    out.blendableLocation = traits.postProcess.location;
    out.blendablePriority = traits.postProcess.priority;
}

// UE UseSubsurfaceProfile과 같다.
bool UsesProfileShading(material::ShadingModelPreset model) noexcept {
    return model == material::ShadingModelPreset::SubsurfaceProfile ||
           model == material::ShadingModelPreset::Eye;
}

// asset에서 유효한 trait, Polyte 대체 머티리얼이다.
struct EffectiveMaterial {
    material::MaterialTraitsDesc traits{};
    AssetId polyteMaterial{};
};

Result<void> ReadEffectiveMaterial(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle asset, const MaterialRootSubstitute& substitute,
                                   CookDependencyOpener& opener, EffectiveMaterial& out) noexcept {
    if (auto root = registry.Resolve<Material>(access, asset)) {
        auto pointer = root.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        out.traits = pointer.Value()->traits;
    } else {
        SystemAllocator scratch;
        MaterialStaticVariantInputs inputs(scratch);
        if (auto resolved =
                ResolveMaterialStaticVariantInputs(registry, access, asset, inputs, &opener);
            !resolved) {
            return resolved;
        }

        out.traits = inputs.traits;
    }

    auto polyte = ResolveMaterialPolyteOverride(registry, access, asset, substitute);
    if (!polyte) {
        return Result<void>::Failure(polyte.Error());
    }

    out.polyteMaterial = polyte.Value();
    return Result<void>::Success();
}

// 객체 참조를 id로 바꿔 out에 쓴다.
Result<void> CopyReference(EditorPackageSet& packages, const Result<ObjectHandle>& asset,
                           MaterialAssetReference& out) noexcept {
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto id = MaterialAssetIdOf(packages, asset.Value());
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    out = MaterialAssetReference{};
    out.assetId = id.Value();
    return Result<void>::Success();
}

Result<void> ReadInherited(EditorPackageSet& packages, AppliedAssetReader* applied,
                           ObjectHandle asset, MaterialInstanceObject& out) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto root = FindAppliedMaterialRoot(packages, applied, asset);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const MaterialRootSubstitute& substitute = root.Value();
    const ObjectHandle parent = substitute.Follow(asset);
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, AssetId{});
    EffectiveMaterial effective;
    if (auto read = ReadEffectiveMaterial(registry, access, parent, substitute, opener, effective);
        !read) {
        return read;
    }

    CopyTraits(effective.traits, out);
    out.polyteMaterial.assetId = effective.polyteMaterial;
    out.isPostProcess = effective.traits.domain == MaterialDomain::PostProcess;
    out.usesRefraction = material::UsesDistortion(effective.traits);
    auto light = ResolveMaterialLightBakeSettings(registry, access, parent, substitute);
    if (!light) {
        return Result<void>::Failure(light.Error());
    }

    out.castShadowAsMasked = light.Value().castShadowAsMasked;
    out.emissiveBoost = light.Value().emissiveBoost;
    out.diffuseBoost = light.Value().diffuseBoost;
    out.exportResolutionScale = light.Value().exportResolutionScale;
    Result<void> copied = CopyReference(
        packages, ResolveMaterialPhysicalMaterial(registry, access, parent, substitute),
        out.physicalMaterial);
    if (copied) {
        copied = CopyReference(packages,
                               ResolveMaterialSubsurfaceProfileOverride(registry, access, parent),
                               out.subsurfaceProfile);
    }

    if (copied) {
        copied = CopyReference(packages,
                               ResolveMaterialSpecularProfileOverride(registry, access, parent),
                               out.specularProfile);
    }

    if (copied) {
        copied =
            CopyReference(packages, ResolveMaterialToonProfileOverride(registry, access, parent),
                          out.toonProfile);
    }

    if (!copied) {
        return copied;
    }

    // 그래프의 profile은 부르는 쪽이 더한다(저장된 참조 표는 함수가 바뀐 뒤 뒤처질 수 있다).
    out.usesSubsurfaceProfile = UsesProfileShading(effective.traits.shadingModel);
    out.usesSpecularProfile = !out.specularProfile.assetId.IsNull();
    out.usesToonProfile = !out.toonProfile.assetId.IsNull();
    if (out.isPostProcess) {
        SystemAllocator scratch;
        // ReplacingTonemapper는 덮어도 벗어날 수 없다. 렌더가 쓰는 값과 같게 읽는다.
        material::MaterialPostProcessTraits traits;
        Array<UserSceneTextureOverride> names(scratch);
        auto post = ResolveMaterialPostProcess(registry, access, parent, traits, names, substitute);
        if (!post) {
            return Result<void>::Failure(post.Error());
        }

        out.blendableLocation = traits.location;
        out.blendablePriority = traits.priority;
    }

    return Result<void>::Success();
}

// 물려받는 속성을 모두 기본값으로 돌린다.
void ClearInherited(MaterialInstanceObject& out) noexcept {
    CopyTraits(material::MaterialTraitsDesc{}, out);
    const MaterialLightBakeSettings light;
    out.castShadowAsMasked = light.castShadowAsMasked;
    out.emissiveBoost = light.emissiveBoost;
    out.diffuseBoost = light.diffuseBoost;
    out.exportResolutionScale = light.exportResolutionScale;
    out.physicalMaterial = {};
    out.subsurfaceProfile = {};
    out.specularProfile = {};
    out.toonProfile = {};
    out.polyteMaterial = {};
    out.isPostProcess = false;
    out.usesRefraction = false;
    out.usesSubsurfaceProfile = false;
    out.usesSpecularProfile = false;
    out.usesToonProfile = false;
}

// override를 켜고 끔과 값으로 맞춘다. 바뀌었으면 참이다.
template <typename T>
bool StoreSetting(Optional<T>& field, bool isOverridden, const T& value) noexcept {
    if (!isOverridden) {
        const bool changed = field.HasValue();
        field.Reset();
        return changed;
    }

    if (field.HasValue() && *field == value) {
        return false;
    }

    field = value;
    return true;
}

// 객체 참조 field를 target으로 바꾼다. target의 형은 T다.
template <typename T>
Result<bool> StoreReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle owner, ObjectRef<T>& field, ObjectHandle target) noexcept {
    if (field.Handle() == target) {
        return Result<bool>::Success(false);
    }

    if (!target.IsNull()) {
        if (auto typed = registry.Resolve<T>(access, target); !typed) {
            return Result<bool>::Failure(typed.Error());
        }
    }

    auto set = registry.SetReference(access, owner, field, target);
    return set ? Result<bool>::Success(true) : Result<bool>::Failure(set.Error());
}

} // namespace

Result<void> ReadInheritedMaterialSettings(EditorPackageSet& packages, ObjectHandle parent,
                                           MaterialInstanceObject& out,
                                           AppliedAssetReader* applied) noexcept {
    ClearInherited(out);
    if (parent.IsNull()) {
        return Result<void>::Success();
    }

    auto read = ReadInherited(packages, applied, parent, out);
    if (!read) {
        ClearInherited(out);
    }

    return read;
}

Result<void> ReadMaterialSettings(EditorPackageSet& packages, ObjectHandle instance,
                                  const MaterialInstanceObject& inherited,
                                  MaterialInstanceObject& out) noexcept {
    auto lease = packages.Registry().Resolve<MaterialInstance>(packages.Access(), instance);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto pointer = lease.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialInstance& source = *pointer.Value();
    VisitSettings(
        out, inherited, source.traitOverrides, source.lightBakeOverrides,
        [](bool& isOverridden, auto& value, const auto& parentValue, const auto& field) noexcept {
            isOverridden = field.HasValue();
            value = isOverridden ? *field : parentValue;
        });
    out.usesRefraction = inherited.usesRefraction;
    out.usesSubsurfaceProfile =
        inherited.usesSubsurfaceProfile || UsesProfileShading(out.shadingModel);
    out.isPostProcess = inherited.isPostProcess;
    out.previewMesh = source.preview.mesh;
    out.overridePolyteMaterial = source.overrideVirtualizedGeometry;
    out.polyteMaterial = inherited.polyteMaterial;
    if (out.overridePolyteMaterial) {
        out.polyteMaterial = MaterialAssetReference{};
        out.polyteMaterial.assetId = source.virtualizedGeometryOverride.asset;
    }

    const auto copy = [&](bool isOverridden, ObjectHandle own, const MaterialAssetReference& parent,
                          MaterialAssetReference& field) noexcept {
        if (!isOverridden) {
            field = parent;
            return Result<void>::Success();
        }

        return CopyReference(packages, Result<ObjectHandle>::Success(own), field);
    };
    out.overridePhysicalMaterial = source.overridePhysicalMaterial;
    out.overrideSubsurfaceProfile = source.overrideSubsurfaceProfile;
    out.overrideSpecularProfile = source.overrideSpecularProfile;
    out.overrideToonProfile = source.overrideToonProfile;
    // 그래프가 쓰지 않아도 자기가 덮었으면 보여야 끌 수 있다(UE와 같다).
    out.usesSpecularProfile =
        inherited.usesSpecularProfile ||
        (source.overrideSpecularProfile && !source.specularProfileOverride.Handle().IsNull());
    out.usesToonProfile =
        inherited.usesToonProfile ||
        (source.overrideToonProfile && !source.toonProfileOverride.Handle().IsNull());
    Result<void> copied = copy(true, source.parent.Handle(), {}, out.parent);
    if (copied) {
        copied = copy(out.overridePhysicalMaterial, source.physicalMaterial.Handle(),
                      inherited.physicalMaterial, out.physicalMaterial);
    }

    if (copied) {
        copied = copy(out.overrideSubsurfaceProfile, source.subsurfaceProfileOverride.Handle(),
                      inherited.subsurfaceProfile, out.subsurfaceProfile);
    }

    if (copied) {
        copied = copy(out.overrideSpecularProfile, source.specularProfileOverride.Handle(),
                      inherited.specularProfile, out.specularProfile);
    }

    if (copied) {
        copied = copy(out.overrideToonProfile, source.toonProfileOverride.Handle(),
                      inherited.toonProfile, out.toonProfile);
    }

    return copied;
}

Result<void> OpenMaterialSettingAssets(EditorPackageSet& packages,
                                       const MaterialInstanceObject& settings,
                                       MaterialSettingAssets& out) noexcept {
    out = MaterialSettingAssets{};
    const struct {
        bool isUsed;
        AssetId id;
        ObjectHandle& asset;
    } wanted[] = {
        {true, settings.parent.assetId, out.parent},
        {settings.overridePhysicalMaterial, settings.physicalMaterial.assetId,
         out.physicalMaterial},
        {settings.overrideSubsurfaceProfile, settings.subsurfaceProfile.assetId,
         out.subsurfaceProfile},
        {settings.overrideSpecularProfile, settings.specularProfile.assetId, out.specularProfile},
        {settings.overrideToonProfile, settings.toonProfile.assetId, out.toonProfile},
    };
    for (const auto& item : wanted) {
        if (!item.isUsed) {
            continue;
        }

        auto opened = OpenMaterialAsset(packages, item.id);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        item.asset = opened.Value();
    }

    return Result<void>::Success();
}

Result<void> CheckPolyteMaterialSetting(EditorPackageSet& packages, ObjectHandle instance,
                                        const MaterialInstanceObject& settings) noexcept {
    const AssetId wanted = settings.polyteMaterial.assetId;
    if (!settings.overridePolyteMaterial || wanted.IsNull()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    {
        // 에셋을 열기 전에 놓는다.
        auto lease = registry.Resolve<MaterialInstance>(access, instance);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto stored = lease.Value().Get();
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }

        if (stored.Value()->virtualizedGeometryOverride.asset == wanted) {
            return Result<void>::Success();
        }
    }

    auto opened = OpenMaterialAsset(packages, wanted);
    if (!opened) {
        return opened.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                     : Result<void>::Failure(opened.Error());
    }

    auto material = registry.Resolve<MaterialBase>(access, opened.Value());
    return material ? Result<void>::Success() : Result<void>::Failure(material.Error());
}

Result<bool> WriteMaterialSettings(EditorPackageSet& packages, ObjectHandle instance,
                                   const MaterialInstanceObject& settings,
                                   const MaterialSettingAssets& assets) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.ResolveForWrite<MaterialInstance>(access, instance);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto pointer = lease.Value().Get();
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    MaterialInstance& target = *pointer.Value();
    bool changed = false;
    const auto store = [&](const auto& stored) noexcept {
        changed |= stored && stored.Value();
        return stored.Error();
    };
    // 실패할 수 있는 것을 먼저 쓴다.
    ErrorCode error =
        store(StoreReference(registry, access, instance, target.parent, assets.parent));
    if (error == ErrorCode::None) {
        error = store(StoreReference(registry, access, instance, target.physicalMaterial,
                                     assets.physicalMaterial));
    }

    if (error == ErrorCode::None) {
        error = store(StoreReference(registry, access, instance, target.subsurfaceProfileOverride,
                                     assets.subsurfaceProfile));
    }

    if (error == ErrorCode::None) {
        error = store(StoreReference(registry, access, instance, target.specularProfileOverride,
                                     assets.specularProfile));
    }

    if (error == ErrorCode::None) {
        error = store(StoreReference(registry, access, instance, target.toonProfileOverride,
                                     assets.toonProfile));
    }

    // 켜지 않았으면 비운다(다른 참조와 같다).
    const AssetId polyteMaterial =
        settings.overridePolyteMaterial ? settings.polyteMaterial.assetId : AssetId{};
    if (error == ErrorCode::None && !(target.virtualizedGeometryOverride.asset == polyteMaterial)) {
        error = target.virtualizedGeometryOverride.TryAssign(polyteMaterial, StringView()).Error();
        changed = true;
    }

    if (error != ErrorCode::None) {
        return Result<bool>::Failure(error);
    }

    const auto assign = [&changed](auto& field, const auto& value) noexcept {
        changed |= !(field == value);
        field = value;
    };
    assign(target.overridePhysicalMaterial, settings.overridePhysicalMaterial);
    assign(target.overrideSubsurfaceProfile, settings.overrideSubsurfaceProfile);
    assign(target.overrideSpecularProfile, settings.overrideSpecularProfile);
    assign(target.overrideToonProfile, settings.overrideToonProfile);
    assign(target.overrideVirtualizedGeometry, settings.overridePolyteMaterial);
    VisitSettings(
        settings, settings, target.traitOverrides, target.lightBakeOverrides,
        [&changed](bool isOverridden, const auto& value, const auto&, auto& field) noexcept {
            changed |= StoreSetting(field, isOverridden, value);
        });
    if (!(target.preview.mesh.assetId == settings.previewMesh.assetId)) {
        target.preview.mesh = settings.previewMesh;
        changed = true;
    }

    return Result<bool>::Success(changed);
}

Span<const StringView> MaterialSettingFields() noexcept {
    return InstanceSettingFields;
}

bool SameMaterialSettings(const MaterialInstanceObject& left,
                          const MaterialInstanceObject& right) noexcept {
    // 한쪽을 override에 쓰고 다른 쪽을 덧써 보면 바뀌는지로 안다.
    SystemAllocator scratch;
    material::MaterialTraitOverrides traits(scratch);
    MaterialLightBakeOverrides light;
    bool changed = false;
    const auto store = [&changed](bool isOverridden, const auto& value, const auto&,
                                  auto& field) noexcept {
        changed |= StoreSetting(field, isOverridden, value);
    };
    VisitSettings(left, left, traits, light, store);
    changed = false;
    VisitSettings(right, right, traits, light, store);
    const auto same = [](bool leftOn, const MaterialAssetReference& leftAsset, bool rightOn,
                         const MaterialAssetReference& rightAsset) noexcept {
        return leftOn == rightOn && (!leftOn || leftAsset.assetId == rightAsset.assetId);
    };
    return !changed && left.parent.assetId == right.parent.assetId &&
           left.functionParent.assetId == right.functionParent.assetId &&
           left.previewMesh.assetId == right.previewMesh.assetId &&
           same(left.overridePhysicalMaterial, left.physicalMaterial,
                right.overridePhysicalMaterial, right.physicalMaterial) &&
           same(left.overrideSubsurfaceProfile, left.subsurfaceProfile,
                right.overrideSubsurfaceProfile, right.subsurfaceProfile) &&
           same(left.overrideSpecularProfile, left.specularProfile, right.overrideSpecularProfile,
                right.specularProfile) &&
           same(left.overrideToonProfile, left.toonProfile, right.overrideToonProfile,
                right.toonProfile) &&
           same(left.overridePolyteMaterial, left.polyteMaterial, right.overridePolyteMaterial,
                right.polyteMaterial);
}

void MaterialSettingMemory::Note(const MaterialInstanceObject& before,
                                 const MaterialInstanceObject& inherited,
                                 MaterialInstanceObject& after) noexcept {
    const auto restore = [](bool isOverridden, auto& value, const auto& parentValue,
                            auto& remembered) noexcept {
        if (isOverridden && remembered.HasValue() && value == parentValue) {
            value = *remembered;
        }
    };
    const auto remember = [](bool isOverridden, const auto& value, const auto&,
                             auto& remembered) noexcept {
        if (isOverridden) {
            remembered = value;
        }
    };
    const auto forget = [](bool isOverridden, const auto&, const auto&, auto& remembered) noexcept {
        if (isOverridden) {
            remembered.Reset();
        }
    };
    VisitSettings(after, inherited, traits_, light_, restore);
    VisitSettings(before, inherited, traits_, light_, remember);
    VisitSettings(after, inherited, traits_, light_, forget);

    const struct {
        bool wasOn;
        bool isOn;
        const MaterialAssetReference& before;
        const MaterialAssetReference& inherited;
        MaterialAssetReference& after;
        Optional<MaterialAssetReference>& remembered;
    } references[] = {
        {before.overridePhysicalMaterial, after.overridePhysicalMaterial, before.physicalMaterial,
         inherited.physicalMaterial, after.physicalMaterial, physicalMaterial_},
        {before.overrideSubsurfaceProfile, after.overrideSubsurfaceProfile,
         before.subsurfaceProfile, inherited.subsurfaceProfile, after.subsurfaceProfile,
         subsurfaceProfile_},
        {before.overrideSpecularProfile, after.overrideSpecularProfile, before.specularProfile,
         inherited.specularProfile, after.specularProfile, specularProfile_},
        {before.overrideToonProfile, after.overrideToonProfile, before.toonProfile,
         inherited.toonProfile, after.toonProfile, toonProfile_},
        {before.overridePolyteMaterial, after.overridePolyteMaterial, before.polyteMaterial,
         inherited.polyteMaterial, after.polyteMaterial, polyteMaterial_},
    };
    for (const auto& item : references) {
        if (item.isOn && item.remembered.HasValue() &&
            item.after.assetId == item.inherited.assetId) {
            item.after = *item.remembered;
        }

        if (item.isOn) {
            item.remembered.Reset();
        } else if (item.wasOn) {
            item.remembered = item.before;
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
