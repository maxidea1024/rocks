// 지형에 놓을 component 채우기(Docs/Design/Terrain 7.9.3절, 9.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainComponentSetup.h"
#include "TerrainNewComponent.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Material/EngineMaterialIds.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <World/World.h>

namespace rocks {

namespace {

bool NewComponentSamePerLod(const Array<TerrainPerLodMaterial>& left,
                            const Array<TerrainPerLodMaterial>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].lodIndex != right[index].lodIndex ||
            !(left[index].material.asset == right[index].material.asset)) {
            return false;
        }
    }

    return true;
}

// 구멍을 칠한 곳이 있는지다. 모두 0이 된 평면은 쓰기가 빼므로 평면이 있으면 구멍이 있다.
bool NewComponentHasHoles(const TerrainComponent& component) noexcept {
    if (component.EditData() == nullptr) {
        return false;
    }

    for (const TerrainEditLayerData& layer : component.EditData()->layers) {
        if (layer.FindWeights(EngineTerrainHoleLayerId) != nullptr) {
            return true;
        }
    }

    return false;
}

// 앞 proxy에서 보이던 머티리얼을 component의 덮어쓰기로 적는다. component에 이미 덮어쓰기가 있으면
// proxy의 값은 보이지 않으므로 그대로 둔다. 구멍을 새 proxy의 머티리얼로 그리게 되면
// holesTakeNewMaterial이 참이 된다.
Result<void> NewComponentKeepMaterials(const TerrainProxy& previous, const TerrainProxy& proxy,
                                       TerrainComponent& component,
                                       bool& holesTakeNewMaterial) noexcept {
    const bool sameSurface =
        previous.terrainMaterial.asset == proxy.terrainMaterial.asset &&
        NewComponentSamePerLod(previous.perLodOverrideMaterials, proxy.perLodOverrideMaterials);
    if (!sameSurface && component.overrideMaterial.asset.IsNull()) {
        // 빈 proxy 머티리얼은 엔진 기본 머티리얼로 그린다. 빈 덮어쓰기는 새 proxy의 것을 뜻하므로
        // 기본 머티리얼을 적는다.
        auto assigned =
            previous.terrainMaterial.asset.IsNull()
                ? component.overrideMaterial.TryAssign(EngineDefaultSurfaceMaterialId, StringView())
                : component.overrideMaterial.TryAssign(previous.terrainMaterial);
        if (!assigned) {
            return assigned;
        }

        // 같은 LOD는 앞의 항목이 이기므로 component의 것 뒤에 잇는다.
        for (const TerrainPerLodMaterial& entry : previous.perLodOverrideMaterials) {
            TerrainPerLodMaterial copy(component.perLodOverrideMaterials.GetAllocator());
            copy.lodIndex = entry.lodIndex;
            if (auto copied = copy.material.TryAssign(entry.material); !copied) {
                return copied;
            }

            if (auto added = component.perLodOverrideMaterials.TryPushBack(Move(copy)); !added) {
                return added;
            }
        }
    }

    if (previous.terrainHoleMaterial.asset == proxy.terrainHoleMaterial.asset ||
        !component.overrideHoleMaterial.asset.IsNull()) {
        return Result<void>::Success();
    }

    if (previous.terrainHoleMaterial.asset.IsNull()) {
        // "구멍 머티리얼 없음"을 뜻하는 덮어쓰기는 없다.
        holesTakeNewMaterial = NewComponentHasHoles(component);
        return Result<void>::Success();
    }

    return component.overrideHoleMaterial.TryAssign(previous.terrainHoleMaterial);
}

} // namespace

Result<void> TerrainFillComponent(World& world, ObjectHandle proxy, ObjectHandle component,
                                  const TerrainComponentPlacement& placement,
                                  TerrainNewComponent& source) noexcept {
    // 옮겨 온 값에는 옛 상대 위치도 있어 자리보다 먼저 쓴다.
    if (auto applied = source.fields.Apply(world, component); !applied) {
        return applied;
    }

    if (auto set = TerrainSetupComponent(world, component, placement, Move(source.editData));
        !set) {
        return set;
    }

    if (source.previousProxy.IsNull() || source.previousProxy == proxy) {
        return Result<void>::Success();
    }

    return world.With<TerrainProxy>(source.previousProxy, [&](TerrainProxy& previous) noexcept {
        return world.With<TerrainProxy>(proxy, [&](TerrainProxy& next) noexcept {
            return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                return NewComponentKeepMaterials(previous, next, value,
                                                 source.holesTakeNewMaterial);
            });
        });
    });
}

Result<void> TerrainFillCollision(World& world, ObjectHandle component,
                                  const TerrainComponentPlacement& placement,
                                  const TerrainNewComponent& source) noexcept {
    if (auto applied = source.collisionFields.Apply(world, component); !applied) {
        return applied;
    }

    return TerrainSetupCollision(world, component, placement.sectionBase,
                                 placement.proxySectionBase);
}

Result<void> TerrainAddProxyComponent(World& world, ObjectHandle proxy,
                                      const TerrainComponentPlacement& placement,
                                      TerrainNewComponent& source) noexcept {
    auto added = world.AddComponent<TerrainComponent>(proxy);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto filled = TerrainFillComponent(world, proxy, added.Value(), placement, source);
        !filled) {
        return filled;
    }

    source.component = added.Value();
    auto collision = world.AddComponent<TerrainCollisionComponent>(proxy);
    if (!collision) {
        return Result<void>::Failure(collision.Error());
    }

    return TerrainFillCollision(world, collision.Value(), placement, source);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
