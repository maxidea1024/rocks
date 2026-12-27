#include "RayGroupCulling.h"

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/AccelerationStructure.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DrawDistance.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RenderInstanceGroup.h>

namespace rocks::render {

namespace {

// 묶음의 그리기 거리다. 최소 거리는 끝 거리가 있을 때만 본다(Docs/Design/Renderer 55.5절).
DrawDistanceRange GroupDrawDistance(const RenderInstanceGroupValues& values) noexcept {
    if (values.fadeEndDistance <= 0.0f) {
        return DrawDistanceRange{};
    }

    return DrawDistanceRange{static_cast<double>(math::Max(values.minDrawDistance, 0.0f)),
                             static_cast<double>(values.fadeEndDistance)};
}

// 카메라 상대 상자의 축 하나에서 가장 가까운 거리와 가장 먼 거리다.
double NearestOnAxis(double minimum, double maximum) noexcept {
    return math::Max(math::Max(minimum, -maximum), 0.0);
}

double FarthestOnAxis(double minimum, double maximum) noexcept {
    return math::Max(math::Abs(minimum), math::Abs(maximum));
}

// chunk의 모든 자리를 IsRayInstanceCulled가 빼는가다. offset은 카메라에서 묶음 원점까지다.
// 인스턴스의 중심과 상자는 chunk 상자 안에 있으므로 가장 가까운 거리로 보면 놓치지 않는다.
bool IsRayChunkCulled(const RayCullingView& view, const DrawDistanceRange& range,
                      const InstanceChunk& chunk, const Vec3d& offset) noexcept {
    const Vec3d minimum =
        offset + Vec3d(chunk.relativeMin.x, chunk.relativeMin.y, chunk.relativeMin.z);
    const Vec3d maximum =
        offset + Vec3d(chunk.relativeMax.x, chunk.relativeMax.y, chunk.relativeMax.z);
    const Vec3d nearest(NearestOnAxis(minimum.x, maximum.x), NearestOnAxis(minimum.y, maximum.y),
                        NearestOnAxis(minimum.z, maximum.z));
    const double nearestSquared = nearest.LengthSquared();
    if (nearestSquared > math::Square(view.radius) ||
        math::Square(static_cast<double>(chunk.largestRadius)) <
            nearestSquared * view.sizeRatioSquared) {
        return true;
    }

    if (range.maximum > 0.0 &&
        nearestSquared > math::Square(range.maximum * view.drawDistanceScale)) {
        return true;
    }

    const Vec3d farthest(FarthestOnAxis(minimum.x, maximum.x), FarthestOnAxis(minimum.y, maximum.y),
                         FarthestOnAxis(minimum.z, maximum.z));
    return range.minimum > 0.0 &&
           farthest.LengthSquared() < math::Square(range.minimum * view.drawDistanceScale);
}

} // namespace

Result<void> PickRayGroupRows(const RenderInstanceGroup& group, const RenderLocalBounds& mesh,
                              const Mat4d& primitiveToWorld, const RayCullingView& view,
                              const ElementRange& gpuRows, Array<uint32>& rows,
                              uint32& culled) noexcept {
    const BoxSphereBounds<double> meshBounds(mesh.center, mesh.extent, mesh.sphereRadius);
    const DrawDistanceRange range = GroupDrawDistance(group.Values());
    const Vec3d offset = primitiveToWorld.GetTranslation() - view.origin;
    for (uint32 chunk = 0; chunk < group.ChunkCount(); ++chunk) {
        const uint64 occupied = group.OccupiedMask(chunk);
        if (occupied == 0) {
            continue;
        }

        if (IsRayChunkCulled(view, range, group.Chunk(chunk), offset)) {
            culled += static_cast<uint32>(platform::PlatformMath::PopCount64(occupied));
            continue;
        }

        for (uint64 left = occupied; left != 0; left &= left - 1) {
            const uint32 slot =
                chunk * InstanceChunkSlots + platform::PlatformMath::CountTrailingZeros64(left);
            const uint32 gpuRow = gpuRows.first + slot;
            if (slot >= gpuRows.count || gpuRow > graphics::MaxRayInstanceValue) {
                continue;
            }

            const BoxSphereBounds<double> bounds = TransformBoxSphereBounds(
                meshBounds, InstanceWorldMatrix(group.Local(slot), primitiveToWorld));
            if (IsRayInstanceCulled(view, bounds, range)) {
                ++culled;
                continue;
            }

            if (auto pushed = rows.TryPushBack(gpuRow); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
