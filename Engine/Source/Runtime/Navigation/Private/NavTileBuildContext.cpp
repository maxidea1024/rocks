// navmesh 빌드 문맥 사본(Docs/Design/Navigation 4.10절 NV4b).
#include <Navigation/NavTileBuildContext.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#include "NavTileContextState.h"

namespace rocks {

NavTileBuildContext::NavTileBuildContext() noexcept = default;

NavTileBuildContext::NavTileBuildContext(const NavTileBuildContext& other) noexcept = default;

NavTileBuildContext::NavTileBuildContext(NavTileBuildContext&& other) noexcept = default;

NavTileBuildContext&
NavTileBuildContext::operator=(const NavTileBuildContext& other) noexcept = default;

NavTileBuildContext& NavTileBuildContext::operator=(NavTileBuildContext&& other) noexcept = default;

NavTileBuildContext::~NavTileBuildContext() = default;

NavTileBuildContext::NavTileBuildContext(
    SharedPtr<const navigation::NavTileContextState> state) noexcept
    : state_(Move(state)) {
}

bool NavTileBuildContext::IsValid() const noexcept {
    return state_.Get() != nullptr;
}

uint64 NavTileBuildContext::BuildSerial() const noexcept {
    return state_.Get() != nullptr ? state_->buildSerial : 0;
}

Vec3d NavTileBuildContext::BoundsCenter() const noexcept {
    if (state_.Get() == nullptr || state_->bounds.IsEmpty()) {
        return Vec3d::Zero();
    }

    Box<double> united = state_->bounds[0];
    for (const Box<double>& box : state_->bounds) {
        united.min = Vec3d(math::Min(united.min.x, box.min.x), math::Min(united.min.y, box.min.y),
                           math::Min(united.min.z, box.min.z));
        united.max = Vec3d(math::Max(united.max.x, box.max.x), math::Max(united.max.y, box.max.y),
                           math::Max(united.max.z, box.max.z));
    }

    return (united.min + united.max) * 0.5;
}

Vec3d NavTileBuildContext::TileCenter(NavTileCoord tile) const noexcept {
    if (state_.Get() == nullptr) {
        return Vec3d::Zero();
    }

    // Recast x = −(X − ox), z = −(Y − oy)이고 tile (tx, ty)는 Recast [t × 폭, (t + 1) × 폭)이다.
    const double width = static_cast<double>(state_->plan.tileWidth);
    const Vec3d& origin = state_->origin;
    return Vec3d(origin.x - (static_cast<double>(tile.x) + 0.5) * width,
                 origin.y - (static_cast<double>(tile.y) + 0.5) * width, origin.z);
}

} // namespace rocks
