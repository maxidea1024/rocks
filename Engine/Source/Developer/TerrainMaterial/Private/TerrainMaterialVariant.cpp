#include "TerrainMaterialVariant.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstanceTags.h>
#include <Material/MaterialStaticVariantRule.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <MaterialSchema/VertexInputUsage.h>

namespace rocks {

namespace {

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

Result<void> DescribeTerrainVariant(const AssetId& source, bool hasLayers,
                                    DerivedAssetDescription& out) noexcept {
    out.type = GeneratedType<MaterialInstance>::Id();
    // 부모는 Hard이면서 Build다(머티리얼 instance의 저장 hook과 같다).
    for (PackageDependencyKind kind : {PackageDependencyKind::Hard, PackageDependencyKind::Build}) {
        if (auto pushed =
                out.dependencies.TryPushBack(PackageDependencyEntry{source, kind, TypeId{}, false});
            !pushed) {
            return pushed;
        }
    }

    // layer가 있으면 weightmap 파라미터의 기본값을 instance가 참조한다. 부모가 이미 가졌으면 실제
    // 패키지에는 없을 수 있지만, 레시피만으로는 알 수 없어 있다고 적는다.
    if (hasLayers) {
        if (auto pushed = out.dependencies.TryPushBack(PackageDependencyEntry{
                material::EmptyWeightmapTextureId, PackageDependencyKind::Hard, TypeId{}, false});
            !pushed) {
            return pushed;
        }
    }

    // 머티리얼 instance의 태그 hook이 저장할 때 남기는 것과 같다.
    StringBuilder<64> parent(out.tags.GetAllocator());
    if (auto written = parent.TryAppendFormat("{}", source.value); !written) {
        return written;
    }

    if (auto added = AddTag(MaterialParentTagKey, parent.View(), out.tags); !added) {
        return added;
    }

    return AddTag(MaterialStaticVariantTagKey, MaterialStaticVariantTagValue, out.tags);
}

Result<void> LinkTerrainVariant(const DerivedAssetBuildContext& context) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    auto type = registry.AcquireType(access, context.source);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsNativeA(NativeTypeKey<MaterialBase>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return FillTerrainVariant(context, [&](NamePool&, MaterialInstance& instance) noexcept {
        return registry.SetReference(access, context.asset, instance.parent, context.source);
    });
}

Result<void> AddTerrainVariantLayer(NamePool& names, StringView layer, uint32 weightmapIndex,
                                    MaterialInstance& instance) noexcept {
    auto name = names.TryIntern(layer);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    material::StaticLayerWeightOverride weight;
    weight.layerName = name.Value();
    weight.weightmapIndex = weightmapIndex;
    return instance.staticLayerWeights.TryPushBack(weight);
}

Result<void> UseOnlyVertexInput(NamePool& names, StringView used,
                                material::MaterialTraitOverrides& traits) noexcept {
    auto added = names.TryIntern(used);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto pushed = traits.addedVertexInputs.TryPushBack(added.Value()); !pushed) {
        return pushed;
    }

    const auto remove = [&](StringView input) noexcept {
        if (input == used) {
            return Result<void>::Success();
        }

        auto name = names.TryIntern(input);
        return name ? traits.removedVertexInputs.TryPushBack(name.Value())
                    : Result<void>::Failure(name.Error());
    };
    for (const StringView mesh : material::MeshVertexInputNames) {
        if (auto removed = remove(mesh); !removed) {
            return removed;
        }
    }

    for (const StringView particle : material::PlumeVertexInputNames) {
        if (auto removed = remove(particle); !removed) {
            return removed;
        }
    }

    if (auto removed = remove(material::RenderTargetQuadVertexInputName); !removed) {
        return removed;
    }

    return remove(material::TerrainVertexInputName);
}

Result<void> EnableGeneratedSwitch(StringView name, MaterialInstance& instance) noexcept {
    material::StaticSwitchOverride enabled(instance.staticSwitchOverrides.GetAllocator());
    material::MakeGeneratedParameterKey(name, enabled.key);
    enabled.value = true;
    return instance.staticSwitchOverrides.TryPushBack(Move(enabled));
}

Result<void> SyncTerrainVariant(const DerivedAssetBuildContext& context) noexcept {
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(context.packages, opens);
    const MaterialCookGatherContext gather{&context.packages.Registry(), context.packages.Access(),
                                           &opener, nodes.Value().Get()};
    bool changed = false;
    return SyncMaterialInstanceReferences(gather, context.asset, changed);
}

} // namespace rocks
