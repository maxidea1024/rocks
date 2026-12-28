#include "DynamicMeshConfig.h"

#include <Config/CVar.h>
#include <World/World.h>

namespace rocks::detail {
namespace {

// UE geometry.DynamicMesh.MaxComplexCollisionTriCount의 기본값이다.
constexpr int32 DefaultMaxCollisionTriangles = 250000;

constinit CVar<int32> MaxCollisionTrianglesVar =
    cvar::Var("dynamic_mesh.max_collision_triangles", DefaultMaxCollisionTriangles)
        .Help("A dynamic mesh with more triangles than this gets no triangle collision "
              "(negative: no limit).");

} // namespace

Result<void> RegisterDynamicMeshConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("dynamic_mesh");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(MaxCollisionTrianglesVar);
}

bool FitsCollisionLimit(const World& world, usize triangles) noexcept {
    const int32 limit = world.Settings() != nullptr
                            ? MaxCollisionTrianglesVar.Get(world.CVarScope())
                            : DefaultMaxCollisionTriangles;
    return limit < 0 || triangles <= static_cast<usize>(limit);
}

} // namespace rocks::detail
