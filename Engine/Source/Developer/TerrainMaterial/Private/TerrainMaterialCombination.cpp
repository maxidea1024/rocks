#include "TerrainDecodedCombination.h"
#include "TerrainMaterialLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceTags.h>
#include <Material/MaterialStaticVariantRule.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>

namespace rocks {

namespace {

// 지형 정점 입력만 컴파일하게 한다. 원본의 메시 정점 입력이 남으면 조합마다 쓰지 않는 메시 셰이더를
// 컴파일한다.
Result<void> UseOnlyTerrainVertexInput(NamePool& names,
                                       material::MaterialTraitOverrides& traits) noexcept {
    auto terrain = names.TryIntern(material::TerrainVertexInputName);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    if (auto pushed = traits.addedVertexInputs.TryPushBack(terrain.Value()); !pushed) {
        return pushed;
    }

    for (StringView mesh : material::MeshVertexInputNames) {
        auto name = names.TryIntern(mesh);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = traits.removedVertexInputs.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 부모가 정한 blend mode가 Opaque면 Masked로 덮는다(UE GetCombinationMaterial,
// L/Private/LandscapeEdit.cpp:603–627). 엔진 기본 머티리얼은 구멍 mask가 없어 덮어도 뚫리지
// 않으므로 그대로 둔다.
Result<void> MaskOpaqueParent(const DerivedAssetBuildContext& context,
                              material::MaterialTraitOverrides& traits) noexcept {
    auto masking = ResolveTerrainHoleMasking(context.packages.Registry(), context.packages.Access(),
                                             context.source);
    if (!masking) {
        return Result<void>::Failure(masking.Error());
    }

    if (masking.Value() == TerrainHoleMasking::Impossible) {
        Log::Warning(LogTerrainMaterial,
                     "Terrain material {Source} has no hole material and is based on the engine "
                     "default material; painted holes stay visible",
                     context.recipe.source);
    } else if (masking.Value() == TerrainHoleMasking::OverrideToMasked) {
        traits.blendMode = BlendMode::Masked;
    }

    return Result<void>::Success();
}

Result<void> FillCombination(const DerivedAssetBuildContext& context,
                             const TerrainDecodedCombination& layers) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = registry.Resolve<MaterialInstance>(access, context.asset);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    MaterialInstance& instance = *pointer.Value();
    if (auto set = registry.SetReference(access, context.asset, instance.parent, context.source);
        !set) {
        return set;
    }

    if (layers.maskHoles) {
        if (auto masked = MaskOpaqueParent(context, instance.traitOverrides); !masked) {
            return masked;
        }
    }

    for (usize index = 0; index < layers.names.Size(); ++index) {
        auto name = names->TryIntern(layers.names[index].View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        material::StaticLayerWeightOverride weight;
        weight.layerName = name.Value();
        weight.weightmapIndex = layers.weightmapIndices[index];
        if (auto pushed = instance.staticLayerWeights.TryPushBack(weight); !pushed) {
            return pushed;
        }
    }

    return UseOnlyTerrainVertexInput(*names, instance.traitOverrides);
}

Result<void> AddTag(StringView key, StringView value, Array<PackageTag>& out) noexcept {
    PackageTag tag(out.GetAllocator());
    if (auto assigned = tag.key.TryAssign(key); !assigned) {
        return assigned;
    }

    if (auto assigned = tag.value.TryAssign(value); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(tag));
}

} // namespace

Result<void> TerrainMaterialCombination::Describe(const DerivedAssetRecipeView& recipe,
                                                  DerivedAssetDescription& out) const noexcept {
    Allocator& allocator = out.tags.GetAllocator();
    TerrainDecodedCombination layers(allocator);
    if (auto read = layers.Read(allocator, recipe.value); !read) {
        return read;
    }

    out.type = GeneratedType<MaterialInstance>::Id();
    // 부모는 Hard이면서 Build다(머티리얼 instance의 저장 hook과 같다).
    for (PackageDependencyKind kind : {PackageDependencyKind::Hard, PackageDependencyKind::Build}) {
        if (auto pushed = out.dependencies.TryPushBack(
                PackageDependencyEntry{recipe.source, kind, TypeId{}, false});
            !pushed) {
            return pushed;
        }
    }

    // 칠한 layer가 있으면 weightmap 파라미터의 기본값을 instance가 참조한다. 부모가 이미 가졌으면
    // 실제 패키지에는 없을 수 있지만, 레시피만으로는 알 수 없어 있다고 적는다.
    if (!layers.names.IsEmpty()) {
        if (auto pushed = out.dependencies.TryPushBack(PackageDependencyEntry{
                material::EmptyWeightmapTextureId, PackageDependencyKind::Hard, TypeId{}, false});
            !pushed) {
            return pushed;
        }
    }

    // 머티리얼 instance의 태그 hook이 저장할 때 남기는 것과 같다.
    StringBuilder<64> parent(allocator);
    if (auto written = parent.TryAppendFormat("{}", recipe.source.value); !written) {
        return written;
    }

    if (auto added = AddTag(MaterialParentTagKey, parent.View(), out.tags); !added) {
        return added;
    }

    return AddTag(MaterialStaticVariantTagKey, MaterialStaticVariantTagValue, out.tags);
}

Result<void>
TerrainMaterialCombination::Build(const DerivedAssetBuildContext& context) const noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    auto type = registry.AcquireType(access, context.source);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsNativeA(NativeTypeKey<MaterialBase>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    TerrainDecodedCombination layers(context.allocator);
    if (auto read = layers.Read(context.allocator, context.recipe.value); !read) {
        return read;
    }

    if (auto filled = FillCombination(context, layers); !filled) {
        return filled;
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(context.packages, opens);
    const MaterialCookGatherContext gather{&registry, access, &opener, nodes.Value().Get()};
    bool changed = false;
    return SyncMaterialInstanceReferences(gather, context.asset, changed);
}

} // namespace rocks
