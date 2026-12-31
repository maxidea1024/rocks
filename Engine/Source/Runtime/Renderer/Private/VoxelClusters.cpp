#include <Renderer/VoxelClusters.h>

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

namespace {

constexpr uint32 ClusterIndexCount = RenderMeshClusterTriangles * 3;
// 셰이더의 float 변환 오차를 덮는 여유(voxel)다.
constexpr double SliceMargin = 0.05;
// 묶음을 고르지 않고 section 전체를 그리는 항목이다.
constexpr uint32 WholeSection = 0xFFFF'FFFFu;

// slice 타일에 나누어 넣을 항목 하나다(묶음 하나 또는 인스턴스의 section 전체).
struct SliceEntry {
    uint32 batch = 0;
    uint32 instance = 0;
    uint32 cluster = 0;
    VoxelSliceRange slices;
};

// brick voxel 공간의 상자가 걸치는 slice다.
bool SlicesOf(const double (&min)[3], const double (&max)[3], double margin,
              VoxelSliceRange& out) noexcept {
    constexpr double size = static_cast<double>(VoxelBrickSize);
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double low = min[axis] - margin;
        const double high = max[axis] + margin;
        // NaN도 겹치지 않음으로 본다.
        if (!(low <= size && high >= 0.0)) {
            return false;
        }

        // 여기서 low·high는 유한한 brick 근처로 자른 뒤에만 정수로 바꾼다.
        const double first = math::Clamp(math::Floor(low), 0.0, size - 1.0);
        const double last = math::Clamp(math::Floor(high), 0.0, size - 1.0);
        out.first[axis] = static_cast<uint8>(first);
        out.last[axis] = static_cast<uint8>(last);
    }

    return true;
}

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

bool SectionWithoutChoice(const RenderScene& scene, const RenderMesh& mesh,
                          const InstanceBatch& batch, Span<const VoxelBatchInstance> rows,
                          double voxelSize) noexcept {
    if (mesh.clusters.IsEmpty() || mesh.sections[batch.section].indexCount <= ClusterIndexCount) {
        return true;
    }

    for (const VoxelBatchInstance& instance : rows) {
        if (VoxelClusterPadding(scene, instance.row, voxelSize) < 0.0) {
            return true;
        }
    }

    return false;
}

// 인스턴스의 world 상자다. 묶음의 자리는 메시 상자를 그 자리로 옮겨 최대 WPO 변위만큼 넓힌다.
BoxSphereBounds<double> InstanceVoxelBounds(const RenderScene& scene, const RenderMesh& mesh,
                                            const VoxelBatchInstance& instance) noexcept {
    if (instance.slot == NoVoxelBatchSlot) {
        return scene.WorldBounds(instance.row);
    }

    BoxSphereBounds<double> bounds = TransformBoxSphereBounds(
        BoxSphereBounds<double>{mesh.bounds.center, mesh.bounds.extent, mesh.bounds.sphereRadius},
        VoxelInstanceLocalToWorld(scene, instance));
    bounds.boxExtent =
        bounds.boxExtent +
        Vec3d::Splat(static_cast<double>(scene.FirstLodWorldOffsetExtent(instance.row)));
    return bounds;
}

// 갱신 페이지의 항목을 묶음·인스턴스·cluster 순으로 모은다.
Result<void> CollectEntries(const RenderScene& scene, const RenderMeshTable& meshes,
                            const VoxelConeTracingSettings& settings, const VoxelPageUpdate& update,
                            Span<const InstanceBatch> batches, Span<const VoxelBatchInstance> rows,
                            Array<SliceEntry>& entries) noexcept {
    // world → brick voxel이다(section 전체의 상자는 world 상자다).
    const VoxelLocalToVoxel worldToVoxel =
        ComputeVoxelLocalToVoxel(settings, update.level, update.page, Mat4d::Identity());
    const double voxelSize = VoxelSizeOfLevel(settings, update.level);
    Array<VoxelClusterHit> hits(entries.GetAllocator());
    for (usize index = 0; index < batches.Size(); ++index) {
        const InstanceBatch& batch = batches[index];
        const RenderMesh* mesh = meshes.Find(batch.mesh);
        if (mesh == nullptr || batch.section >= mesh->sections.Size()) {
            continue;
        }

        if (batch.offset > rows.Size() || batch.count > rows.Size() - batch.offset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<const VoxelBatchInstance> own = rows.Slice(batch.offset, batch.count);
        const bool whole = SectionWithoutChoice(scene, *mesh, batch, own, voxelSize);
        for (uint32 instance = 0; instance < batch.count; ++instance) {
            SliceEntry entry;
            entry.batch = static_cast<uint32>(index);
            entry.instance = instance;
            if (whole) {
                const BoxSphereBounds<double> bounds =
                    InstanceVoxelBounds(scene, *mesh, own[instance]);
                entry.cluster = WholeSection;
                if (FindVoxelSlices(worldToVoxel, bounds.origin - bounds.boxExtent,
                                    bounds.origin + bounds.boxExtent, entry.slices)) {
                    if (auto pushed = entries.TryPushBack(entry); !pushed) {
                        return pushed;
                    }
                }

                continue;
            }

            const VoxelLocalToVoxel localToVoxel =
                ComputeVoxelLocalToVoxel(settings, update.level, update.page,
                                         VoxelInstanceLocalToWorld(scene, own[instance]));
            if (auto found =
                    FindVoxelClusters(*mesh, batch.section, localToVoxel, hits,
                                      VoxelClusterPadding(scene, own[instance].row, voxelSize));
                !found) {
                return found;
            }

            if (auto reserved = entries.TryEnsureCapacity(entries.Size() + hits.Size());
                !reserved) {
                return reserved;
            }

            for (const VoxelClusterHit& hit : hits) {
                entry.cluster = hit.cluster;
                entry.slices = hit.slices;
                (void)entries.TryPushBack(entry);
            }
        }
    }

    return Result<void>::Success();
}

// 타일 하나의 항목을 그리기로 잇는다.
Result<void> AppendTileDraws(const RenderMeshTable& meshes, Span<const InstanceBatch> batches,
                             Span<const SliceEntry> entries, Span<const uint32> order,
                             VoxelSlicePlan& out) noexcept {
    const SliceEntry* previous = nullptr;
    for (const uint32 index : order) {
        const SliceEntry& entry = entries[index];
        const RenderMeshSection& section =
            meshes.Find(batches[entry.batch].mesh)->sections[batches[entry.batch].section];
        const bool whole = entry.cluster == WholeSection;
        if (previous != nullptr && previous->batch == entry.batch) {
            if (whole) {
                // 사이의 겹치지 않는 인스턴스는 잘려 나가므로 한 번에 그린다.
                VoxelSliceDraw& draw = out.draws[out.draws.Size() - 1];
                draw.instanceCount = entry.instance - draw.instance + 1;
                previous = &entry;
                continue;
            }

            if (previous->instance == entry.instance && previous->cluster + 1 == entry.cluster) {
                RenderMeshSection& range = out.ranges[out.ranges.Size() - 1];
                range.indexCount =
                    math::Min(range.indexCount + ClusterIndexCount,
                              section.firstIndex + section.indexCount - range.firstIndex);
                previous = &entry;
                continue;
            }
        }

        RenderMeshSection range = section;
        if (!whole) {
            const uint32 offset = entry.cluster * ClusterIndexCount;
            range.firstIndex = section.firstIndex + offset;
            range.indexCount = math::Min(ClusterIndexCount, section.indexCount - offset);
        }

        const bool sameDraw = previous != nullptr && previous->batch == entry.batch &&
                              previous->instance == entry.instance;
        if (auto pushed = out.ranges.TryPushBack(range); !pushed) {
            return pushed;
        }

        if (sameDraw) {
            ++out.draws[out.draws.Size() - 1].rangeCount;
        } else if (auto pushed = out.draws.TryPushBack(
                       VoxelSliceDraw{entry.batch, entry.instance, 1,
                                      static_cast<uint32>(out.ranges.Size() - 1), 1});
                   !pushed) {
            return pushed;
        }

        previous = &entry;
    }

    return Result<void>::Success();
}

} // namespace

Mat4d VoxelInstanceLocalToWorld(const RenderScene& scene,
                                const VoxelBatchInstance& instance) noexcept {
    const Mat4d& primitive = scene.LocalToWorld(instance.row);
    return instance.slot == NoVoxelBatchSlot
               ? primitive
               : InstanceWorldMatrix(scene.InstanceGroup(instance.row)->Local(instance.slot),
                                     primitive);
}

bool FindVoxelSlices(const VoxelLocalToVoxel& localToVoxel, const Vec3d& min, const Vec3d& max,
                     VoxelSliceRange& out, double padding) noexcept {
    const Vec3d center = (min + max) * 0.5;
    const Vec3d extent = (max - min) * 0.5;
    double low[3];
    double high[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const Vec4d& row = localToVoxel.rows[axis];
        const double middle = row.x * center.x + row.y * center.y + row.z * center.z + row.w;
        const double half =
            math::Abs(row.x) * extent.x + math::Abs(row.y) * extent.y + math::Abs(row.z) * extent.z;
        low[axis] = middle - half;
        high[axis] = middle + half;
    }

    return SlicesOf(low, high, SliceMargin + padding, out);
}

double VoxelClusterPadding(const RenderScene& scene, uint32 row, double voxelSize) noexcept {
    if (!scene.FirstLodWorldOffsetActive(row)) {
        return 0.0;
    }

    const double extent = static_cast<double>(scene.FirstLodWorldOffsetExtent(row));
    return extent > 0.0 ? extent / voxelSize : -1.0;
}

Result<void> FindVoxelClusters(const RenderMesh& mesh, uint32 section,
                               const VoxelLocalToVoxel& localToVoxel, Array<VoxelClusterHit>& out,
                               double padding) noexcept {
    out.Clear();
    const uint32 count = RenderMeshClusterCount(mesh.sections[section].indexCount / 3);
    const uint32 first = mesh.firstClusters[section];
    const uint32 firstGroup = mesh.firstClusterGroups[section];
    for (uint32 begin = 0; begin < count; begin += RenderMeshClustersPerGroup) {
        VoxelClusterHit hit;
        const RenderMeshCluster& group =
            mesh.clusterGroups[firstGroup + begin / RenderMeshClustersPerGroup];
        if (!FindVoxelSlices(localToVoxel, ToDouble(group.min), ToDouble(group.max), hit.slices,
                             padding)) {
            continue;
        }

        const uint32 end = math::Min(begin + RenderMeshClustersPerGroup, count);
        for (uint32 cluster = begin; cluster < end; ++cluster) {
            const RenderMeshCluster& box = mesh.clusters[first + cluster];
            if (!FindVoxelSlices(localToVoxel, ToDouble(box.min), ToDouble(box.max), hit.slices,
                                 padding)) {
                continue;
            }

            hit.cluster = cluster;
            if (auto pushed = out.TryPushBack(hit); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BuildVoxelSlicePlan(const RenderScene& scene, const RenderMeshTable& meshes,
                                 const VoxelConeTracingSettings& settings,
                                 const VoxelPageUpdate& update, Span<const InstanceBatch> batches,
                                 Span<const VoxelBatchInstance> rows,
                                 VoxelSlicePlan& out) noexcept {
    out.ranges.Clear();
    out.draws.Clear();
    Array<SliceEntry> entries(out.draws.GetAllocator());
    if (auto collected = CollectEntries(scene, meshes, settings, update, batches, rows, entries);
        !collected) {
        return collected;
    }

    // 항목을 걸치는 타일마다 순서를 지켜 나눈다(세기 → 자리 → 넣기).
    uint32 next[VoxelSlicePlan::TileCount + 1] = {};
    const auto eachTile = [](const SliceEntry& entry, auto&& visit) noexcept {
        for (uint32 axis = 0; axis < VoxelMaterialAxisCount; ++axis) {
            for (uint32 slice = entry.slices.first[axis]; slice <= entry.slices.last[axis];
                 ++slice) {
                visit(axis * VoxelBrickSize + slice);
            }
        }
    };
    for (const SliceEntry& entry : entries) {
        eachTile(entry, [&next](uint32 tile) noexcept { ++next[tile + 1]; });
    }

    for (uint32 tile = 0; tile < VoxelSlicePlan::TileCount; ++tile) {
        next[tile + 1] += next[tile];
    }

    uint32 begins[VoxelSlicePlan::TileCount + 1];
    for (uint32 tile = 0; tile <= VoxelSlicePlan::TileCount; ++tile) {
        begins[tile] = next[tile];
    }

    Array<uint32> order(out.draws.GetAllocator());
    if (auto sized = order.TryResize(begins[VoxelSlicePlan::TileCount]); !sized) {
        return sized;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        eachTile(entries[index],
                 [&](uint32 tile) noexcept { order[next[tile]++] = static_cast<uint32>(index); });
    }

    for (uint32 tile = 0; tile < VoxelSlicePlan::TileCount; ++tile) {
        out.firstDraws[tile] = static_cast<uint32>(out.draws.Size());
        if (auto appended = AppendTileDraws(
                meshes, batches, entries.View(),
                order.View().Slice(begins[tile], begins[tile + 1] - begins[tile]), out);
            !appended) {
            return appended;
        }
    }

    out.firstDraws[VoxelSlicePlan::TileCount] = static_cast<uint32>(out.draws.Size());
    return Result<void>::Success();
}

} // namespace rocks::render
