#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <Core/Algorithms.h>
#include <Material/Material.generated.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <TerrainTools/Cook/TerrainGrassMaterialAssets.h>

namespace rocks {

namespace {

// 머티리얼 해시가 읽는 에셋인지다. 텍스처 같은 다른 에셋의 내용은 해시에 들지 않는다.
bool IsGrassMaterialGraph(const AssetIndexEntry& entry) noexcept {
    return IsTerrainGrassMaterial(entry) || entry.type == GeneratedType<MaterialFunction>::Id() ||
           entry.type == GeneratedType<MaterialFunctionInstance>::Id() ||
           entry.type == GeneratedType<MaterialAggregate>::Id();
}

} // namespace

bool IsTerrainGrassMaterial(const AssetIndexEntry& entry) noexcept {
    return entry.type == GeneratedType<Material>::Id() ||
           entry.type == GeneratedType<MaterialInstance>::Id();
}

Result<void> CollectTerrainGrassMaterialAssets(const AssetIndex& index, const AssetId& material,
                                               Array<AssetId>& out) noexcept {
    out.Clear();
    if (!material.IsNull()) {
        if (auto added = out.TryPushBack(material); !added) {
            return added;
        }
    }

    for (usize at = 0; at < out.Size(); ++at) {
        auto entry = index.FindById(out[at]);
        if (!entry || !IsGrassMaterialGraph(*entry.Value())) {
            continue;
        }

        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            auto target = index.FindById(dependency.asset);
            if ((target && !IsGrassMaterialGraph(*target.Value())) ||
                out.Contains(dependency.asset)) {
                continue;
            }

            if (auto added = out.TryPushBack(dependency.asset); !added) {
                return added;
            }
        }
    }

    algo::Sort(out.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
