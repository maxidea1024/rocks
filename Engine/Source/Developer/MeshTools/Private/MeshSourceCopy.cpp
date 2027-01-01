#include "MeshSourceCopy.h"

#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>

#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

Result<void> CopyMeshSource(const MeshSourceData& source, MeshSourceData& out) noexcept {
    out.formatVersion = source.formatVersion;
    out.vertexCount = source.vertexCount;
    out.cornerCount = source.cornerCount;
    out.edgeCount = source.edgeCount;
    out.polygonCount = source.polygonCount;
    out.triangleCount = source.triangleCount;
    out.polygonGroupCount = source.polygonGroupCount;
    out.topology = source.topology;
    out.attributes.Clear();
    return out.attributes.TryAppend(source.attributes.View());
}

Result<void> CopySlotNames(const StaticMesh& mesh, NamePool& names, Array<String>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<NameLease> leases(allocator);
    Array<StringView> views(allocator);
    if (auto acquired = AcquireSlotNames(names, mesh.materialSlots, leases, views); !acquired) {
        return acquired;
    }

    for (const StringView view : views) {
        String name(allocator);
        if (auto copied = name.TryAppend(view); !copied) {
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
