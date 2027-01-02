#include "MeshMaskReader.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../Preview/MeshPreview.h"
#include "MeshMaterialMasks.h"
#include "MeshUvChannels.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>

namespace rocks::editor {

namespace mesh_mask_reader_file {

namespace {

using MaskResult = Result<SharedPtr<const MaterialMaskData>>;

// 머티리얼 자신이 가진 마스크다(없으면 빈 handle).
ObjectHandle MaskOf(ObjectRegistry& registry, ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return {};
    }

    if (auto root = registry.Resolve<Material>(registry.OwnerAccess(), material)) {
        const auto value = root.Value().Get();
        return value ? value.Value()->physicalMaterialMask.Handle() : ObjectHandle{};
    }

    auto instance = registry.Resolve<MaterialInstance>(registry.OwnerAccess(), material);
    if (!instance) {
        return {};
    }

    const auto value = instance.Value().Get();
    return value ? value.Value()->physicalMaterialMask.Handle() : ObjectHandle{};
}

// 마스크의 텍셀을 읽는다. 그림이 없으면 null이다.
MaskResult ReadMask(ObjectRegistry& registry, ObjectHandle handle, Allocator& allocator) noexcept {
    auto borrowed = registry.Resolve<PhysicalMaterialMask>(registry.OwnerAccess(), handle);
    auto outermost = registry.GetOutermost(registry.OwnerAccess(), handle);
    if (!borrowed || !outermost) {
        return MaskResult::Failure(borrowed ? outermost.Error() : borrowed.Error());
    }

    // 텍셀은 마스크가 든 패키지의 bulk다.
    auto package = registry.Resolve<Package>(registry.OwnerAccess(), outermost.Value());
    if (!package) {
        return MaskResult::Failure(package.Error());
    }

    const auto mask = borrowed.Value().Get();
    const auto owner = package.Value().Get();
    if (!mask || !owner) {
        return MaskResult::Failure(mask ? owner.Error() : mask.Error());
    }

    if (!mask.Value()->HasMask()) {
        return MaskResult::Success({});
    }

    auto bytes = owner.Value()->BulkBytes(mask.Value()->cells);
    return bytes ? mask.Value()->MakeMaskData(allocator, bytes.Value())
                 : MaskResult::Failure(bytes.Error());
}

// 셰이더는 없는 채널을 마지막 채널로 읽는다. 모든 LOD에 있어야 마스크가 제자리에 보인다.
bool HasUvChannel(const StaticMesh& mesh, uint32 channel) noexcept {
    for (const StaticMeshRenderLod& lod : mesh.renderData.lods) {
        if (channel >= CountRenderUvChannels(lod)) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace mesh_mask_reader_file

using namespace mesh_mask_reader_file;

Result<void> ReadMeshMaterialMasks(const PreviewStaticMesh& mesh, MeshMaterialMasks& out) noexcept {
    Allocator& allocator = out.masks.GetAllocator();
    out.masks.Clear();
    out.slots.Clear();
    // masks와 번호가 같은 마스크 에셋이다.
    Array<ObjectHandle> read(allocator);
    for (usize slot = 0; slot < mesh.value.materialSlots.Size(); ++slot) {
        const ObjectHandle handle =
            MaskOf(mesh.registry, mesh.value.materialSlots[slot].material.Handle());
        if (handle.IsNull()) {
            continue;
        }

        usize index = 0;
        while (index < read.Size() && !(read[index] == handle)) {
            ++index;
        }

        if (index == read.Size()) {
            MaskResult mask = ReadMask(mesh.registry, handle, allocator);
            if (!mask) {
                Log::Warning(LogEditorMesh,
                             "The physical material mask of material slot {Slot} could not be read "
                             "({Error})",
                             slot, ErrorCodeName(mask.Error()));
                continue;
            }

            if (!mask.Value()) {
                continue;
            }

            const uint32 channel = mask.Value()->uvChannel;
            if (!HasUvChannel(mesh.value, channel)) {
                Log::Warning(LogEditorMesh,
                             "The physical material mask of material slot {Slot} uses UV channel "
                             "{Channel}, which not every LOD of the mesh has",
                             slot, channel);
                continue;
            }

            auto named = read.TryPushBack(handle);
            auto added = named ? out.masks.TryPushBack(Move(mask.Value())) : Move(named);
            if (!added) {
                return added;
            }
        }

        if (auto added = out.slots.TryPushBack({static_cast<uint32>(slot), index}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
