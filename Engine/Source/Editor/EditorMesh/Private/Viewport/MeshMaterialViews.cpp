#include "MeshMaterialViews.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 미리보기 메시의 머티리얼을 바꾸는 보기다(Docs/Design/MeshEditor 21.3절 3).
namespace rocks::editor {

bool MeshMaterialViews::Update(World& world, const MeshMaterialTarget& target,
                               bool vertexColors) noexcept {
    if (!vertexColors) {
        if (mesh_.IsNull()) {
            return false;
        }

        mesh_ = {};
        if (const auto restored = Restore(world, target.component); !restored) {
            Log::Warning(LogEditorMesh, "The mesh materials could not be restored ({Error})",
                         ErrorCodeName(restored.Error()));
        }

        return true;
    }

    if (target.mesh.IsNull() || target.mesh == mesh_) {
        return false;
    }

    mesh_ = target.mesh;
    if (const auto shown = ShowVertexColors(world, target); !shown) {
        Log::Warning(LogEditorMesh, "The vertex colors could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    return true;
}

Result<void> MeshMaterialViews::ShowVertexColors(World& world,
                                                 const MeshMaterialTarget& target) const noexcept {
    const usize count = math::Min(target.slots, static_cast<usize>(ComponentMaterialSlotCount));
    if (count < target.slots) {
        Log::Warning(LogEditorMesh,
                     "Only the first {Count} of {Slots} material slots show the vertex colors",
                     count, target.slots);
    }

    SoftObjectRef<MaterialBase> material(allocator_);
    material.asset = EngineVertexColorMaterialId;
    return world.With<StaticMeshComponent>(
        target.component, [&](StaticMeshComponent& component) noexcept -> Result<void> {
            // 앞 메시에 슬롯이 더 많았을 수 있다.
            if (auto removed = component.TruncateOverrideMaterials(count); !removed) {
                return removed;
            }

            for (usize slot = 0; slot < count; ++slot) {
                if (auto set = component.SetMaterial(static_cast<int32>(slot), material); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
}

Result<void> MeshMaterialViews::Restore(World& world, ObjectHandle component) const noexcept {
    return world.With<StaticMeshComponent>(component, [](StaticMeshComponent& mesh) noexcept {
        return mesh.TruncateOverrideMaterials(0);
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
