#include <Plume/PlumeMeshStaticSwitchMaterials.h>

#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeMeshRendererProperties.h>

namespace rocks {

namespace {

// out에 없으면 더한다(null은 더하지 않는다).
Result<void> StaticSwitchAddUnique(Array<ObjectHandle>& out, ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return Result<void>::Success();
    }

    for (const ObjectHandle& earlier : out) {
        if (earlier == material) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(material);
}

// 메시 하나의 슬롯 머티리얼(덮어쓰기 반영)을 out에 더한다. 에디터 메시는 renderData가 비어 섹션이
// 쓰는 슬롯을 알 수 없으므로 materialSlots 전부를 본다(PUD470 — UE보다 넓다).
Result<void> StaticSwitchAddMesh(const StaticMesh& mesh,
                                 const PlumeMeshRendererProperties& renderer,
                                 Array<ObjectHandle>& out) noexcept {
    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        ObjectHandle material = mesh.materialSlots[slot].material.Handle();
        if (renderer.enableMaterialOverrides && slot < renderer.overrideMaterials.Size()) {
            const ObjectHandle explicitMaterial =
                renderer.overrideMaterials[slot].explicitMaterial.Handle();
            material = explicitMaterial.IsNull() ? material : explicitMaterial;
        }

        if (auto added = StaticSwitchAddUnique(out, material); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlumeCollectMeshStaticSwitchMaterials(ObjectRegistry& registry,
                                                   const ObjectAccessContext& access,
                                                   const PlumeMeshRendererProperties& renderer,
                                                   Array<ObjectHandle>& out) noexcept {
    out.Clear();
    for (usize element = 0; element < renderer.meshes.Size(); ++element) {
        const ObjectHandle handle = renderer.meshes[element].mesh.Handle();
        if (handle.IsNull()) {
            continue;
        }

        auto borrowed = registry.Resolve<StaticMesh>(access, handle);
        if (!borrowed) {
            out.Clear();
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            out.Clear();
            return Result<void>::Failure(value.Error());
        }

        if (auto added = StaticSwitchAddMesh(*value.Value(), renderer, out); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

bool PlumeMeshRendererBindsUserMesh(const PlumeMeshRendererProperties& renderer) noexcept {
    for (usize element = 0; element < renderer.meshes.Size(); ++element) {
        if (!renderer.meshes[element].meshParameterBinding.name.IsEmpty()) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
