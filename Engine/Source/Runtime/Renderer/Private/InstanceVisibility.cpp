#include <Renderer/InstanceVisibility.h>

#include <Core/Math/IntersectionOverlap.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

namespace instance_visibility_file {

// 셰이더는 거리를 float로 구한다. 그 오차로 셰이더가 그릴 인스턴스의 chunk를 먼저 빼지 않게 두는
// 상대 여유다.
constexpr double DistanceSlack = 1e-4;

// 판정할 묶음 하나다. firstCell은 이 묶음의 첫 chunk가 표시 배열에서 갖는 번호다.
struct GroupCells {
    uint32 row = 0;
    usize firstCell = 0;
    const RenderInstanceGroup* group = nullptr;
    // 묶음의 world 원점(cm)과 chunk 상자를 늘리는 WPO 변위 한도다.
    Vec3d origin{};
    double pad = 0.0;
};

// chunk 하나의 상자다. world 축이고 묶음 원점 상대(cm)다.
struct ChunkBox {
    Vec3d minimum;
    Vec3d maximum;
    // 가장 큰 인스턴스의 경계 구 반지름(cm)이다.
    double largestRadius = 0.0;
};

ChunkBox BoxOf(const InstanceChunk& chunk) noexcept {
    return ChunkBox{Vec3d(chunk.relativeMin.x, chunk.relativeMin.y, chunk.relativeMin.z),
                    Vec3d(chunk.relativeMax.x, chunk.relativeMax.y, chunk.relativeMax.z),
                    static_cast<double>(chunk.largestRadius)};
}

// 카메라에서 상자(카메라 상대)까지 축 하나의 가장 가까운 거리와 가장 먼 거리다.
double NearestOnAxis(double minimum, double maximum) noexcept {
    return minimum > 0.0 ? minimum : (maximum < 0.0 ? -maximum : 0.0);
}

double FarthestOnAxis(double minimum, double maximum) noexcept {
    return math::Max(math::Abs(minimum), math::Abs(maximum));
}

// 상자 안에 중심이 있는 인스턴스가 거리 범위 안일 수 있는가다. offset은 카메라 → 묶음 원점이다.
bool MayBeInRange(const RenderInstanceGroupValues& values, const ChunkBox& box, const Vec3d& offset,
                  double scale) noexcept {
    // 최소 거리는 끝 거리가 있을 때만 본다(55.5절).
    if (!DependsOnViewDistance(values)) {
        return true;
    }

    const Vec3d minimum = box.minimum + offset;
    const Vec3d maximum = box.maximum + offset;
    const Vec3d nearest(NearestOnAxis(minimum.x, maximum.x), NearestOnAxis(minimum.y, maximum.y),
                        NearestOnAxis(minimum.z, maximum.z));
    const double end = values.fadeEndDistance * scale * (1.0 + DistanceSlack);
    if (Dot(nearest, nearest) > end * end) {
        return false;
    }

    if (values.minDrawDistance > 0.0f) {
        const Vec3d farthest(FarthestOnAxis(minimum.x, maximum.x),
                             FarthestOnAxis(minimum.y, maximum.y),
                             FarthestOnAxis(minimum.z, maximum.z));
        const double start = values.minDrawDistance * scale * (1.0 - DistanceSlack);
        if (Dot(farthest, farthest) < start * start) {
            return false;
        }
    }

    return true;
}

// 그림자를 보는 화면 cameras 가운데 하나라도 상자 안의 인스턴스를 거리로 빼지 않는가다.
bool MayBeInShadowRange(const GroupCells& entry, const ChunkBox& box,
                        Span<const RenderViewResult> cameras) noexcept {
    const RenderInstanceGroupValues& values = entry.group->Values();
    bool inRange = cameras.IsEmpty() || !DependsOnViewDistance(values);
    for (usize index = 0; index < cameras.Size() && !inRange; ++index) {
        const RenderView& view = cameras[index].view;
        inRange =
            MayBeInRange(values, box, entry.origin - view.cameraLocation, view.viewDistanceScale);
    }

    return inRange;
}

// 상자 안의 인스턴스 가운데 그림자를 드리울 만큼 크게 보이는 것이 있을 수 있는가다. 가장 큰
// 인스턴스가 카메라에 가장 가까운 자리에 있다고 본다.
bool MayBeLargeCaster(const GroupCells& entry, const ChunkBox& box, double threshold,
                      Span<const RenderViewResult> cameras) noexcept {
    bool isLarge = cameras.IsEmpty() || threshold <= 0.0;
    for (usize index = 0; index < cameras.Size() && !isLarge; ++index) {
        const Vec3d camera = cameras[index].view.cameraLocation - entry.origin;
        const Vec3d nearest(math::Clamp(camera.x, box.minimum.x, box.maximum.x),
                            math::Clamp(camera.y, box.minimum.y, box.maximum.y),
                            math::Clamp(camera.z, box.minimum.z, box.maximum.z));
        isLarge = ShadowCasterIsLargeEnough(entry.origin + nearest, box.largestRadius + entry.pad,
                                            threshold, cameras.Slice(index, 1));
    }

    return isLarge;
}

// chunk를 감싸는 world 구다. WPO 변위 한도를 더한다.
struct ChunkSphere {
    Vec3d center;
    double radius = 0.0;
};

ChunkSphere SphereOf(const GroupCells& entry, const ChunkBox& box) noexcept {
    const Vec3d extent = (box.maximum - box.minimum) * 0.5 + Vec3d(entry.pad, entry.pad, entry.pad);
    return ChunkSphere{entry.origin + (box.minimum + box.maximum) * 0.5, extent.Length()};
}

// rows의 묶음마다 인스턴스가 있는 chunk를 test(GroupCells, ChunkBox)로 거른다. test의 답은 bit이고
// 0이면 뺀다. bits가 있으면 고른 chunk의 답을 나란히 담는다.
template <typename Test>
Result<void> SelectChunks(const RenderScene& scene, Span<const uint32> rows,
                          WorkerScheduler& scheduler, Allocator& scratch, VisibleInstances& out,
                          const Test& test, Array<uint32>* bits = nullptr) noexcept {
    out.Clear();
    if (bits != nullptr) {
        bits->Clear();
    }

    Array<GroupCells> groups(scratch);
    usize cells = 0;
    for (const uint32 row : rows) {
        const RenderInstanceGroup* group = scene.InstanceGroup(row);
        if (group == nullptr) {
            continue;
        }

        const GroupCells entry{row, cells, group, scene.LocalToWorld(row).GetTranslation(),
                               scene.WorldOffsetExtent(row)};
        if (auto pushed = groups.TryPushBack(entry); !pushed) {
            return pushed;
        }

        cells += group->ChunkCount();
    }

    if (groups.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<uint32> selected(scratch);
    if (auto sized = selected.TryResize(cells); !sized) {
        return sized;
    }

    ParallelForOptions options;
    options.minBatchSize = InstanceVisibilityMinBatchChunks;
    auto done = ParallelFor(
        scheduler, scratch, cells,
        [&groups, &selected, &test](usize begin, usize end) noexcept {
            // begin을 담은 묶음부터 본다(firstCell 오름차순, 빈 묶음은 다음 것과 번호가 같다).
            usize low = 0;
            usize high = groups.Size();
            while (high - low > 1) {
                const usize middle = low + (high - low) / 2;
                if (groups[middle].firstCell <= begin) {
                    low = middle;
                } else {
                    high = middle;
                }
            }

            for (usize cell = begin; cell < end; ++cell) {
                while (cell - groups[low].firstCell >= groups[low].group->ChunkCount()) {
                    ++low;
                }

                const GroupCells& entry = groups[low];
                const uint32 chunk = static_cast<uint32>(cell - entry.firstCell);
                selected[cell] =
                    entry.group->OccupiedMask(chunk) != 0
                        ? static_cast<uint32>(test(entry, BoxOf(entry.group->Chunk(chunk))))
                        : 0u;
            }
        },
        options);
    if (!done) {
        return done;
    }

    usize count = 0;
    for (const uint32 answer : selected) {
        count += answer != 0 ? 1u : 0u;
    }

    Result<void> reserved = out.groups.TryReserve(groups.Size());
    if (reserved) {
        reserved = out.chunks.TryReserve(count);
    }

    if (reserved && bits != nullptr) {
        reserved = bits->TryReserve(count);
    }

    if (!reserved) {
        return reserved;
    }

    for (const GroupCells& entry : groups) {
        VisibleInstanceGroup result;
        result.row = entry.row;
        result.firstChunk = static_cast<uint32>(out.chunks.Size());
        for (uint32 chunk = 0; chunk < entry.group->ChunkCount(); ++chunk) {
            if (selected[entry.firstCell + chunk] == 0) {
                continue;
            }

            (void)out.chunks.TryPushBack(VisibleInstanceChunk{chunk, result.instanceCount});
            if (bits != nullptr) {
                (void)bits->TryPushBack(selected[entry.firstCell + chunk]);
            }

            result.instanceCount += static_cast<uint32>(
                platform::PlatformMath::PopCount64(entry.group->OccupiedMask(chunk)));
        }

        result.chunkCount = static_cast<uint32>(out.chunks.Size()) - result.firstChunk;
        (void)out.groups.TryPushBack(result);
    }

    return Result<void>::Success();
}

} // namespace instance_visibility_file

using namespace instance_visibility_file;

bool DependsOnViewDistance(const RenderInstanceGroupValues& values) noexcept {
    // 끝 거리가 없으면 최소 거리도 보지 않고 fade도 없다.
    return values.fadeEndDistance > 0.0f;
}

Result<void> SelectViewInstances(const RenderScene& scene, const RenderView& view,
                                 Span<const uint32> rows, WorkerScheduler& scheduler,
                                 Allocator& scratch, VisibleInstances& out) noexcept {
    return SelectChunks(
        scene, rows, scheduler, scratch, out,
        [&view](const GroupCells& entry, const ChunkBox& box) noexcept {
            const Vec3d offset = entry.origin - view.cameraLocation;
            if (!MayBeInRange(entry.group->Values(), box, offset, view.viewDistanceScale)) {
                return false;
            }

            const Vec3d pad(entry.pad, entry.pad, entry.pad);
            return Overlap(view.frustum,
                           Box<double>(box.minimum + offset - pad, box.maximum + offset + pad)) ==
                   QueryResult::Hit;
        });
}

Span<const RenderViewResult> ShadowDistanceViews(Span<const RenderViewResult> views,
                                                 const ShadowViewGroup& group,
                                                 const ShadowViewSetup& setup) noexcept {
    switch (setup.kind) {
    case ShadowViewKind::Cascade:
        return views.Slice(setup.contextView, 1);
    case ShadowViewKind::VoxelSun:
        return Span<const RenderViewResult>();
    default:
        return views.Slice(group.firstView, group.viewCount);
    }
}

Span<const RenderViewResult>
ShadowInstanceDistanceViews(Span<const RenderViewResult> distanceViews) noexcept {
    return distanceViews.Size() <= MaxShadowCullCameras ? distanceViews
                                                        : Span<const RenderViewResult>();
}

Result<void> SelectShadowInstances(const RenderScene& scene, const ShadowViewSetup& setup,
                                   Span<const RenderViewResult> distanceViews,
                                   double casterThreshold, bool cachesStatic,
                                   Span<const uint32> rows, WorkerScheduler& scheduler,
                                   Allocator& scratch, VisibleInstances& out) noexcept {
    const Span<const RenderViewResult> cameras = ShadowInstanceDistanceViews(distanceViews);
    return SelectChunks(scene, rows, scheduler, scratch, out,
                        [&scene, &setup, cameras, casterThreshold,
                         cachesStatic](const GroupCells& entry, const ChunkBox& box) noexcept {
                            const ChunkSphere sphere = SphereOf(entry, box);
                            const double threshold = ShadowCasterSizeThreshold(
                                scene, entry.row, cachesStatic, casterThreshold);
                            return MayBeInShadowRange(entry, box, cameras) &&
                                   MayBeLargeCaster(entry, box, threshold, cameras) &&
                                   ShadowCasterOverlaps(setup, sphere.center, sphere.radius);
                        });
}

Result<void> SelectVirtualShadowInstances(const RenderScene& scene,
                                          Span<const VirtualShadowMap> maps,
                                          Span<const RenderViewResult> distanceViews,
                                          Span<const uint32> rows, WorkerScheduler& scheduler,
                                          Allocator& scratch, VisibleInstances& out,
                                          Array<uint32>& chunkMaps) noexcept {
    const Span<const RenderViewResult> cameras = ShadowInstanceDistanceViews(distanceViews);
    return SelectChunks(
        scene, rows, scheduler, scratch, out,
        [maps, cameras](const GroupCells& entry, const ChunkBox& box) noexcept {
            const ChunkSphere sphere = SphereOf(entry, box);
            return MayBeInShadowRange(entry, box, cameras)
                       ? VirtualShadowMapsTouching(maps, sphere.center, sphere.radius)
                       : 0u;
        },
        &chunkMaps);
}

} // namespace rocks::render
