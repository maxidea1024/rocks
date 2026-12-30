// 지형 LOD 머티리얼 목록(Docs/Design/Terrain 3.10.1절 — UE GetLandscapeMaterial
// L/Private/Landscape.cpp:1163–1190·5327–5344, UpdateMaterialInstances_Internal
// L/Private/LandscapeEdit.cpp:659–697).
#include <Terrain/Render/TerrainLodMaterials.h>

#include <Core/Error.h>

namespace rocks {

namespace {

// 한 층의 LOD 덮어쓰기다(머티리얼이 있는 첫 항목 — 없으면 null).
AssetId TerrainLodOverrideIn(const TerrainLodMaterialSource& source, int32 lodIndex) noexcept {
    if (lodIndex < 0) {
        return AssetId{};
    }

    for (const TerrainPerLodMaterial& entry : source.perLod) {
        if (entry.lodIndex == lodIndex && !entry.material.asset.IsNull()) {
            return entry.material.asset;
        }
    }

    return AssetId{};
}

} // namespace

AssetId TerrainLodMaterials::MaterialFor(const TerrainLodMaterialSource& component,
                                         const TerrainLodMaterialSource& proxy,
                                         int32 lodIndex) noexcept {
    if (const AssetId found = TerrainLodOverrideIn(component, lodIndex); !found.IsNull()) {
        return found;
    }

    if (!component.material.IsNull()) {
        return component.material;
    }

    if (const AssetId found = TerrainLodOverrideIn(proxy, lodIndex); !found.IsNull()) {
        return found;
    }

    return proxy.material;
}

Result<void> TerrainLodMaterials::Build(const TerrainLodMaterialSource& component,
                                        const TerrainLodMaterialSource& proxy,
                                        int32 lodCount) noexcept {
    materials.Clear();
    lodToMaterial.Clear();
    if (lodCount < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 머티리얼 수는 LOD 수를 넘지 않으므로 여기서 잡으면 아래 넣기는 실패하지 않는다.
    const usize count = static_cast<usize>(lodCount);
    if (auto reserved = materials.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = lodToMaterial.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    const AssetId base = MaterialFor(component, proxy, -1);
    const AssetId first = MaterialFor(component, proxy, 0);
    usize lastAdded = 0;
    for (int32 lod = 0; lod < lodCount; ++lod) {
        AssetId material = MaterialFor(component, proxy, lod);
        // LOD 0만 덮어썼으면 기본 머티리얼로 돌아가지 않는다(LOD 0 덮어쓰기가 모두를 덮는다).
        if (material == base && base != first) {
            material = first;
        }

        usize found = 0;
        while (found < materials.Size() && materials[found] != material) {
            ++found;
        }

        if (found == materials.Size()) {
            (void)materials.TryPushBack(material);
            lastAdded = found;
        }

        // 번호는 줄지 않는다(먼 LOD가 가까운 LOD 머티리얼로 되돌아가지 않는다).
        (void)lodToMaterial.TryPushBack(static_cast<uint8>(found > lastAdded ? found : lastAdded));
    }

    return Result<void>::Success();
}

} // namespace rocks
