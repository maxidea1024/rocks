#include "PolyteVoxelSource.h"

namespace rocks::polyte_build {

Result<void> VoxelSource::Build(const VoxelSurface& base, Span<const VoxelSurface* const> surfaces,
                                Span<const PolyteAttachment> attachments) noexcept {
    base_ = &base;
    surfaces_.Clear();
    attachments_.Clear();
    Array<BoxTree::Box> boxes(attachments_.GetAllocator());
    if (!surfaces_.TryAppend(surfaces) || !attachments_.TryReserve(attachments.Size()) ||
        !boxes.TryReserve(attachments.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<BoxTree::Box> partBoxes(attachments_.GetAllocator());
    for (const VoxelSurface* surface : surfaces) {
        BoxTree::Box box;
        const Span<const Vec3> positions = surface->Mesh().positions.View();
        for (usize index = 0; index < positions.Size(); ++index) {
            const Vec3& at = positions[index];
            box.min = index == 0 ? at
                                 : Vec3(math::Min(box.min.x, at.x), math::Min(box.min.y, at.y),
                                        math::Min(box.min.z, at.z));
            box.max = index == 0 ? at
                                 : Vec3(math::Max(box.max.x, at.x), math::Max(box.max.y, at.y),
                                        math::Max(box.max.z, at.z));
        }

        if (!partBoxes.TryPushBack(box)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PolyteAttachment& attachment : attachments) {
        Placed placed;
        placed.source = attachment;
        placed.placement = Placement(attachment.transform);
        BoxTree::Box box;
        const BoxTree::Box& part = partBoxes[attachment.part];
        placed.placement.Box(part.min, part.max, box.min, box.max);
        placed.box = box;
        (void)attachments_.TryPushBack(placed);
        (void)boxes.TryPushBack(box);
    }

    return tree_.Build(boxes.View());
}

VoxelSourceHit VoxelSource::Trace(const Vec3d& origin, const Vec3d& direction) const noexcept {
    VoxelSourceHit best;
    const TriangleBvhHit base = base_->Trace(origin, direction);
    if (base.triangle != TriangleBvhNoTriangle) {
        best = VoxelSourceHit{true, base.distance, base.triangle, 0};
    }

    tree_.ForEachHit(
        origin, direction, best.found ? best.distance : 1.0,
        [&](uint32 number, double limit) noexcept {
            const Placed& placed = attachments_[number];
            const TriangleBvhHit hit =
                surfaces_[placed.source.part]->Trace(placed.placement.InversePoint(origin),
                                                     placed.placement.InverseDirection(direction));
            const bool closer =
                hit.triangle != TriangleBvhNoTriangle &&
                (!best.found || hit.distance < best.distance ||
                 (hit.distance == best.distance && best.placed != 0 && number + 1 < best.placed));
            if (closer) {
                best = VoxelSourceHit{true, hit.distance, hit.triangle, number + 1};
            }

            return best.found ? math::Min(best.distance, limit) : limit;
        });
    return best;
}

SurfacePoint VoxelSource::PointAt(const VoxelSourceHit& hit, const Vec3d& position) const noexcept {
    const Vec3d place =
        hit.placed != 0 ? attachments_[hit.placed - 1].placement.InversePoint(position) : position;
    SurfacePoint point = SurfaceOf(hit.placed).PointAt(hit.triangle, place);
    point.placed = hit.placed;
    return point;
}

Vec3d VoxelSource::NormalAt(const SurfacePoint& point) const noexcept {
    Vec3d normal = SurfaceOf(point.placed).NormalAt(point);
    if (point.placed != 0) {
        normal = attachments_[point.placed - 1].placement.Normal(normal);
    }

    const double length = normal.Length();
    return length > 0.0 ? normal / length : Vec3d::UnitZ();
}

} // namespace rocks::polyte_build
