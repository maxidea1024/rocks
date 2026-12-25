#include <Renderer/VoxelLightChanges.h>

namespace rocks::render {

VoxelLightChanges::VoxelLightChanges(Allocator& allocator) noexcept : lights_(allocator) {
}

Result<void> VoxelLightChanges::Collect(Span<const VoxelInjectLight> before,
                                        Span<const uint32> beforeRows,
                                        Span<const VoxelInjectLight> now,
                                        Span<const uint32> nowRows) noexcept {
    lights_.Clear();
    everywhere_ = false;
    if (before.Size() != beforeRows.Size() || now.Size() != nowRows.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize old = 0;
    usize current = 0;
    while (old < before.Size() || current < now.Size()) {
        const bool onlyOld =
            current >= now.Size() || (old < before.Size() && beforeRows[old] < nowRows[current]);
        const bool onlyNew =
            !onlyOld && (old >= before.Size() || nowRows[current] < beforeRows[old]);
        const bool changed = onlyOld || onlyNew || before[old] != now[current];
        if (changed && !onlyNew) {
            if (auto added = Add(before[old]); !added) {
                return added;
            }
        }

        if (changed && !onlyOld) {
            if (auto added = Add(now[current]); !added) {
                return added;
            }
        }

        old += onlyNew ? 0u : 1u;
        current += onlyOld ? 0u : 1u;
    }

    return Result<void>::Success();
}

bool VoxelLightChanges::Touches(const Vec3d& min, const Vec3d& max) const noexcept {
    if (everywhere_) {
        return true;
    }

    for (const VoxelInjectLight& light : lights_) {
        if (VoxelLightReaches(light, min, max)) {
            return true;
        }
    }

    return false;
}

Result<void> VoxelLightChanges::Add(const VoxelInjectLight& light) noexcept {
    // 색이 0인 광원은 켜기 전이나 끈 뒤다. 더하는 빛이 없다.
    if (light.color.x == 0.0 && light.color.y == 0.0 && light.color.z == 0.0) {
        return Result<void>::Success();
    }

    if (light.kind == VoxelInjectKindDirectional || !(light.invRadius > 0.0)) {
        everywhere_ = true;
        return Result<void>::Success();
    }

    return lights_.TryPushBack(light);
}

} // namespace rocks::render
