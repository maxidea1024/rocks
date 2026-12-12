// 경로 값 형식이다(Docs/Design/Navigation 3.2절·4.6절 NV2a).
#include <World/Navigation/NavPath.h>

namespace rocks {

NavPath::NavPath(Allocator& allocator) noexcept : points(allocator), corridor(allocator) {
}

double NavPath::Length() const noexcept {
    double length = 0.0;
    for (usize i = 1; i < points.Size(); ++i) {
        length += (points[i].location - points[i - 1].location).Length();
    }

    return length;
}

Result<void> NavPath::TryCopyFrom(const NavPath& source) noexcept {
    if (&source == this) {
        return Result<void>::Success();
    }

    points.Clear();
    corridor.Clear();
    if (auto copied = points.TryAppend(source.points.View()); !copied) {
        return copied;
    }

    if (auto copied = corridor.TryAppend(source.corridor.View()); !copied) {
        points.Clear();
        return copied;
    }

    cost = source.cost;
    partial = source.partial;
    navMeshVersion = source.navMeshVersion;
    agentIndex = source.agentIndex;
    navMeshBuildSerial = source.navMeshBuildSerial;
    return Result<void>::Success();
}

} // namespace rocks
