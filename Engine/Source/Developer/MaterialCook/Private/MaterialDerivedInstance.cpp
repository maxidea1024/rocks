#include <MaterialCook/MaterialDerivedInstance.h>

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
#include <MaterialSchema/VertexInputUsage.h>

// 파생 static 변형 instance의 공용 부분이다(지형 조합 머티리얼에서 옮김 — Docs/Design/Plume/
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절 PUR23).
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

Result<void> DescribeMaterialDerivedInstance(const AssetId& source,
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

Result<void> LinkMaterialDerivedInstance(const DerivedAssetBuildContext& context) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    auto type = registry.AcquireType(access, context.source);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsNativeA(NativeTypeKey<MaterialBase>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return FillMaterialDerivedInstance(
        context, [&](NamePool&, MaterialInstance& instance) noexcept {
            return registry.SetReference(access, context.asset, instance.parent, context.source);
        });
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

Result<void> SyncMaterialDerivedInstance(const DerivedAssetBuildContext& context) noexcept {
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
