// 칸의 크기(Docs/Design/Foliage 8.8절 "스트리밍 셀의 크기").
#include <Foliage/Cells/FoliageCellComponent.h>

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <World/ComponentAssetBoundsSource.h>

namespace rocks {

namespace {

// 식생 하나가 차지하는 상자를 local에 합친다.
void AddPlantBounds(const Vector3<float>& position, const Quaternion<float>& turn,
                    const Vector3<float>& scale, const ComponentBounds* mesh,
                    ComponentBounds& local, bool& hasBounds) noexcept {
    ComponentBounds plant;
    plant.origin = Vec3d(position.x, position.y, position.z);
    if (mesh != nullptr) {
        auto rotation = Quatd(turn.x, turn.y, turn.z, turn.w).TryNormalize();
        const Transform placed(rotation ? rotation.Value() : Quatd::Identity(), plant.origin,
                               Vec3d(scale.x, scale.y, scale.z));
        plant = TransformComponentBounds(*mesh, placed.ToMatrix(), BoundsSphereRule::BoxExtent);
    }

    local = hasBounds ? UnionBoxSphereBounds(local, plant) : plant;
    hasBounds = true;
}

} // namespace

void FoliageCellComponent::AddBlockBounds(uint32 block, const ComponentBounds* mesh,
                                          ComponentBounds& local, bool& hasBounds) const noexcept {
    if (block < cookedBlocks_.Size()) {
        for (const FoliageCookedInstance& instance : cookedBlocks_[block].instances) {
            const FoliagePlacedInstance plant = instance.ToPlaced();
            AddPlantBounds(plant.position, plant.rotation, plant.scale, mesh, local, hasBounds);
        }

        return;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (block < blocks_.Size()) {
        for (const FoliageInstance& instance : blocks_[block].instances) {
            AddPlantBounds(instance.position, instance.rotation, instance.scale, mesh, local,
                           hasBounds);
        }
    }
#endif
}

bool FoliageCellComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    ComponentBounds sum;
    bool hasBounds = false;
    for (usize block = 0; block < types_.Size(); ++block) {
        AddBlockBounds(static_cast<uint32>(block), nullptr, sum, hasBounds);
    }

    if (hasBounds) {
        local = sum;
    }

    return hasBounds;
}

bool FoliageCellComponent::TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                                    ComponentBounds& local) const noexcept {
    ComponentBounds sum;
    bool hasBounds = false;
    bool isAnyKnown = false;
    for (usize block = 0; block < types_.Size(); ++block) {
        const uint32 index = static_cast<uint32>(block);
        // 빈 묶음의 메시는 읽게 하지 않는다.
        ComponentBounds places;
        bool hasPlants = false;
        AddBlockBounds(index, nullptr, places, hasPlants);
        if (!hasPlants) {
            continue;
        }

        ComponentBounds mesh;
        const AssetId& type = types_[block].asset;
        const bool isKnown = !type.IsNull() && source.Find(type, mesh);
        isAnyKnown = isAnyKnown || isKnown;
        if (isKnown) {
            AddBlockBounds(index, &mesh, sum, hasBounds);
        } else {
            sum = hasBounds ? UnionBoxSphereBounds(sum, places) : places;
            hasBounds = true;
        }
    }

    if (isAnyKnown) {
        local = sum;
    }

    return isAnyKnown;
}

ComponentBounds FoliageCellComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds local;
    return TryLocalBounds(local)
               ? TransformComponentBounds(local, world.ToMatrix(), LocalBoundsSphereRule())
               : SceneComponent::CalcBounds(world);
}

bool FoliageCellComponent::TryBoundsFromAssets(const Transform& world,
                                               ComponentAssetBoundsSource& source,
                                               ComponentBounds& bounds) const noexcept {
    ComponentBounds local;
    if (!TryLocalBoundsFromAssets(source, local)) {
        return false;
    }

    bounds = TransformComponentBounds(local, world.ToMatrix(), LocalBoundsSphereRule());
    return true;
}

} // namespace rocks
