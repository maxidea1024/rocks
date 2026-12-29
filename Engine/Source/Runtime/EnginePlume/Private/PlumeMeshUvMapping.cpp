#include "PlumeMeshUvMapping.h"

#include "PlumeUvTriangleSearch.h"

#include <Core/Move.h>

// UV 매핑 만들기·찾기다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md).
namespace rocks {

PlumeMeshUvMapping::PlumeMeshUvMapping(Allocator& allocator, AssetLease lease,
                                       const StaticMeshLodVertices& vertices, uint32 uvSet) noexcept
    : lease_(Move(lease)), vertices_(vertices), uvSet_(uvSet), tree_(allocator) {
}

PlumeMeshUvMapping::PlumeMeshUvMapping(Allocator& allocator, AssetLease lease,
                                       const SkinnedMeshLodVertices& vertices,
                                       uint32 uvSet) noexcept
    : lease_(Move(lease)), vertices_(vertices), uvSet_(uvSet), tree_(allocator) {
}

Result<void> PlumeMeshUvMapping::Build() noexcept {
    const usize indices =
        Visit([](const auto& window) noexcept { return window.IndexCount(); }, vertices_);
    const int32 triangles = static_cast<int32>(indices / 3);
    if (auto built = PlumeBuildUvQuadTree(tree_, triangles, Uvs()); !built) {
        tree_.Clear();
        return built;
    }

    return Result<void>::Success();
}

int32 PlumeMeshUvMapping::FindAt(const Vec2d& uv, float tolerance, Vec3d& bary) const noexcept {
    return PlumeFindUvTriangleAt(tree_, Uvs(), uv, tolerance, bary);
}

int32 PlumeMeshUvMapping::FindIn(const Box2<double>& box, Vec3d& bary) const noexcept {
    return PlumeFindUvTriangleIn(tree_, Uvs(), box, bary);
}

} // namespace rocks
