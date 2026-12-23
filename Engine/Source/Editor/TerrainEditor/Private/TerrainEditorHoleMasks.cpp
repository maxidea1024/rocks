// 구멍을 낼 수 있는 머티리얼 찾기(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"
#include "TerrainEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <TerrainEditor/TerrainEditorHoleMasks.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>
#include <World/World.h>

namespace rocks {

namespace {

// component의 구멍을 그릴 머티리얼이다. 없으면 null이다.
AssetId HoleMaskMaterial(World& world, ObjectHandle component) noexcept {
    AssetId found;
    (void)world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        return world.With<TerrainProxy>(value.GetOwner(), [&](TerrainProxy& proxy) noexcept {
            for (const AssetId& material :
                 {value.overrideHoleMaterial.asset, proxy.terrainHoleMaterial.asset,
                  value.overrideMaterial.asset, proxy.terrainMaterial.asset}) {
                if (found.IsNull()) {
                    found = material;
                }
            }
        });
    });
    return found;
}

// 다시 하면 될 수 있는 오류다. 머티리얼이 어떤지 말해 주지 않는다.
bool HoleMaskIsPassing(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Busy ||
           error == ErrorCode::NotReady;
}

} // namespace

bool TerrainEditorHoleMasks::CanShowHoles(World& world,
                                          Span<const ObjectHandle> components) noexcept {
    // 이웃한 component는 대개 머티리얼이 같다.
    AssetId last;
    for (const ObjectHandle component : components) {
        const AssetId material = HoleMaskMaterial(world, component);
        if (material.IsNull()) {
            return false;
        }

        if (!(material == last) && !HasMask(material)) {
            return false;
        }

        last = material;
    }

    return true;
}

void TerrainEditorHoleMasks::PackagesChanged() noexcept {
    if (known_.IsEmpty()) {
        return;
    }

    known_.Clear();
    (void)onDropped_.ExecuteIfBound();
}

bool TerrainEditorHoleMasks::HasMask(const AssetId& material) noexcept {
    if (const bool* known = known_.Find(material)) {
        return *known;
    }

    auto opened = TerrainEditorOpenAsset(services_, material);
    const Result<bool> masked =
        opened ? HasTerrainVisibilityMask(*opened.Value().set, opened.Value().representative)
               : Result<bool>::Failure(opened.Error());
    if (!masked && !warned_.Contains(material)) {
        // 적어 두지 못하면 다음에 한 번 더 알린다.
        (void)warned_.Add(material);
        Log::Warning(LogTerrainEditor,
                     "Holes cannot be painted where terrain material {Material} is used, because "
                     "it could not be read: {Error}",
                     material, ErrorCodeName(TerrainEditorAssetClassError(masked.Error())));
    }

    if (!masked && HoleMaskIsPassing(masked.Error())) {
        return false;
    }

    if (masked) {
        (void)warned_.Erase(material);
    }

    const bool hasMask = masked && masked.Value();
    // 기억하지 못하면 다음에 다시 읽는다.
    (void)known_.Insert(material, hasMask);
    return hasMask;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
