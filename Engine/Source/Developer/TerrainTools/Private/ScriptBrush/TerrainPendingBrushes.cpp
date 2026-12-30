// 지형 전체의 스크립트 brush 검사와 떼기(Docs/Design/Terrain 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainWorldEditLayers.h"
#include "TerrainPendingBrushes.h"

#include <Core/Containers/Array.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <World/World.h>

namespace rocks {

Result<bool> HasPendingTerrainBrushes(World& world, const TerrainInfo& info) noexcept {
    using PendingResult = Result<bool>;
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        return PendingResult::Success(false);
    }

    Array<TerrainWorldEditLayer> layers(TerrainAllocator());
    if (auto read = ReadTerrainWorldEditLayers(world, info, layers); !read) {
        return PendingResult::Failure(read.Error());
    }

    auto stages = TerrainBrushStageSet::Collect(world, info, layers.View());
    if (!stages) {
        return PendingResult::Failure(stages.Error());
    }

    if (stages.Value().Stages().IsEmpty()) {
        return PendingResult::Success(false);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return PendingResult::Failure(listed.Error());
    }

    for (const ObjectHandle component : components) {
        auto current =
            world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                const TerrainComponentEditData* const data = value.EditData();
                return data != nullptr &&
                       stages.Value().AreRowsCurrent(data->merged.brushStages.View());
            });
        if (!current) {
            return PendingResult::Failure(current.Error());
        }

        if (!current.Value()) {
            return PendingResult::Success(true);
        }
    }

    return PendingResult::Success(false);
}

Result<void> DetachTerrainBrushes(World& world, ObjectHandle terrain) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        return Result<void>::Success();
    }

    // 떼는 동안 목록이 바뀔 수 있다.
    Array<ObjectHandle> brushes(TerrainAllocator());
    if (auto copied = brushes.TryAppend(subsystem->Brushes()); !copied) {
        return copied;
    }

    for (const ObjectHandle brush : brushes) {
        auto found = TerrainScriptBrushBinding::FindTerrain(world, brush);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value() != terrain) {
            continue;
        }

        if (auto detached = TerrainScriptBrushBinding::Detach(world, brush); !detached) {
            return detached;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
