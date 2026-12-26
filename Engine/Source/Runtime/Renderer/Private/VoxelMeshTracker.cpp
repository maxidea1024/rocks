#include <Renderer/VoxelMeshTracker.h>

#include "OutwardFloat.h"
#include "VoxelMeshGroup.h"

#include <Base/NumericLimits.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>

// view 하나의 메시 voxel 점유·바뀜 추적이다(Docs/Design/Renderer 55.5절 RSI3a).
namespace rocks::render {

namespace {

constexpr uint64 VoxelMeshHashOffset = 0xCBF2'9CE4'8422'2325ull;
constexpr uint64 VoxelMeshHashPrime = 0x0000'0100'0000'01B3ull;

// FNV-1a를 32 bit 값 단위로 잇는다.
uint64 MixVoxelMeshHash(uint64 hash, uint32 value) noexcept {
    return (hash ^ value) * VoxelMeshHashPrime;
}

uint64 MixVoxelMeshHash(uint64 hash, float value) noexcept {
    return MixVoxelMeshHash(hash, platform::BitCast<uint32>(value));
}

VoxelBounds EmptyVoxelBounds() noexcept {
    return VoxelBounds{Vec3d::Splat(NumericLimits<double>::Max()),
                       Vec3d::Splat(NumericLimits<double>::Lowest())};
}

void GrowVoxelBounds(VoxelBounds& bounds, const VoxelBounds& added) noexcept {
    bounds.min = Vec3d(math::Min(bounds.min.x, added.min.x), math::Min(bounds.min.y, added.min.y),
                       math::Min(bounds.min.z, added.min.z));
    bounds.max = Vec3d(math::Max(bounds.max.x, added.max.x), math::Max(bounds.max.y, added.max.y),
                       math::Max(bounds.max.z, added.max.z));
}

VoxelBounds PlacedVoxelBox(const VoxelMeshGroup::Box& box, const Vec3d& origin) noexcept {
    return VoxelBounds{origin + Vec3d(box.min.x, box.min.y, box.min.z),
                       origin + Vec3d(box.max.x, box.max.y, box.max.z)};
}

// bits의 켜진 bit마다 body(chunk의 자리 번호)를 부른다.
template <typename Body>
void ForEachChunkSlot(uint32 chunk, uint64 bits, Body&& body) noexcept {
    for (uint64 left = bits; left != 0; left &= left - 1) {
        body(chunk * InstanceChunkSlots +
             static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left)));
    }
}

// voxel로 만드는 행인가다.
bool IsVoxelizedMeshRow(const RenderScene& scene, uint32 row) noexcept {
    // 입자(53.13절)는 메시 정점이 없다. UE Lumen 장면도 Niagara sprite를 넣지 않는다. 거리장이나
    // 동적 간접 조명에서 뺀 행은 모든 동적 GI 방식에서 빠진다(MRD42). 지형의 Polyte 메시는
    // heightmap이 대신 들어간다(지형 16.6절).
    constexpr uint32 Excluded =
        RenderInstanceNoDistanceField | RenderInstanceNoDynamicIndirect | RenderInstancePolyteOnly;
    if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceVisible) == 0 ||
        (scene.Flags(row) & Excluded) != 0 || scene.Kind(row) == RenderInstanceKind::Particles ||
        scene.Kind(row) == RenderInstanceKind::SplineMesh) {
        return false;
    }

    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (VoxelMeshTracker::IsVoxelizedItem(item)) {
            return true;
        }
    }

    return false;
}

// 점유한 자리의 모양과 재질 값 해시를 chunk에 담는다.
void HashVoxelChunk(const RenderInstanceGroup& group, uint32 chunk,
                    VoxelMeshGroup::Chunk& out) noexcept {
    out.shape = VoxelMeshHashOffset;
    out.values = VoxelMeshHashOffset;
    ForEachChunkSlot(chunk, out.occupied, [&](uint32 slot) noexcept {
        for (const auto& column : group.Local(slot).columns) {
            for (const float value : column) {
                out.shape = MixVoxelMeshHash(out.shape, value);
            }
        }

        out.values = MixVoxelMeshHash(out.values, group.Random(slot));
        for (const float value : group.CustomData(slot)) {
            out.values = MixVoxelMeshHash(out.values, value);
        }
    });
}

} // namespace

VoxelMeshTracker::VoxelMeshTracker(Allocator& allocator) noexcept
    : allocator_(&allocator), rows_(allocator),
      layers_{VoxelPageCounts(allocator), VoxelPageCounts(allocator)}, slotScratch_(allocator) {
}

VoxelMeshTracker::~VoxelMeshTracker() = default;

bool VoxelMeshTracker::IsVoxelizedItem(const DrawItemKey& item) noexcept {
    return item.pass == MeshPass::PositionDepth || item.pass == MeshPass::MaterialDepth;
}

Result<void> VoxelMeshTracker::Configure(const VoxelConeTracingSettings& settings) noexcept {
    Clear();
    for (VoxelPageCounts& layer : layers_) {
        if (auto configured = layer.Configure(settings); !configured) {
            return configured;
        }
    }

    return Result<void>::Success();
}

void VoxelMeshTracker::Clear() noexcept {
    rows_.Clear();
    for (VoxelPageCounts& layer : layers_) {
        layer.Clear();
    }

    seenFrame_ = 0;
    seenApply_ = 0;
}

Result<void> VoxelMeshTracker::Update(const RenderScene& scene, const Vec3d& camera) noexcept {
    for (VoxelPageCounts& layer : layers_) {
        layer.MoveWindow(camera);
    }

    if (auto read = ReadScene(scene); !read) {
        // 고치다 만 수는 쓸 수 없다.
        Clear();
        return read;
    }

    RefillLayer(false);
    RefillLayer(true);
    seenFrame_ = scene.LastFrame();
    seenApply_ = scene.ApplyCount();
    return Result<void>::Success();
}

Result<void> VoxelMeshTracker::ReadScene(const RenderScene& scene) noexcept {
    const usize rowCount = scene.RowCount();
    if (auto sized = rows_.TryResize(math::Max(rowCount, rows_.Size())); !sized) {
        return sized;
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        const uint32 row = static_cast<uint32>(index);
        Row& entry = rows_[index];
        if (index >= rowCount || !IsVoxelizedMeshRow(scene, row)) {
            RemoveRow(entry);
            continue;
        }

        Row now;
        ReadValues(scene, row, now);
        if (!IsSamePlacement(scene, row, entry, now)) {
            // 행 전체에 걸리는 값이 바뀌면 옛 상자는 옛 층에서, 새 상자는 새 층에서 모두 다시
            // 만든다(36.6c절).
            RemoveRow(entry);
            if (auto added = AddRow(scene, row, now); !added) {
                return added;
            }

            entry = Move(now);
            continue;
        }

        const bool hasNewMaterials = entry.materialKey != now.materialKey;
        entry.materialKey = now.materialKey;
        if (entry.group) {
            // 묶음의 바뀐 자리 목록은 마지막 적용 한 번의 것이다. 그 앞의 적용을 보지 못했으면 이
            // 행이 그 사이에 바뀌었는지만 안다.
            const bool isConsecutive = scene.ApplyCount() <= seenApply_ + 1;
            const RenderInstanceGroup& group = *scene.InstanceGroup(row);
            if (scene.DirtyFrame(row) > seenFrame_ &&
                (!isConsecutive || group.HasUpdate(scene.LastFrame()))) {
                if (auto updated = UpdateGroup(scene, row, entry); !updated) {
                    return updated;
                }
            }
        }

        if (hasNewMaterials) {
            MarkRowStale(row);
        }
    }

    return rows_.TryResize(rowCount);
}

void VoxelMeshTracker::ReadValues(const RenderScene& scene, uint32 row, Row& out) noexcept {
    out.tracked = true;
    out.localToWorld = scene.LocalToWorld(row);
    out.local = scene.LocalBounds(row);
    out.mesh = scene.Mesh(row);
    out.worldOffsetExtent = scene.WorldOffsetExtent(row);
    out.generation = scene.Generation(row);
    out.movable = (scene.Flags(row) & RenderInstanceMovable) != 0;
    out.sectionKey = VoxelMeshHashOffset;
    out.materialKey = VoxelMeshHashOffset;
    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (IsVoxelizedItem(item)) {
            out.sectionKey = MixVoxelMeshHash(out.sectionKey, item.section);
            out.sectionKey = MixVoxelMeshHash(out.sectionKey, static_cast<uint32>(item.pass));
        } else if (item.pass == MeshPass::BasePass) {
            out.materialKey = MixVoxelMeshHash(out.materialKey, item.material.slot.index);
            out.materialKey = MixVoxelMeshHash(out.materialKey, item.material.slot.generation);
        }
    }

    if (scene.InstanceGroup(row) == nullptr) {
        const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
        out.bounds =
            VoxelBounds{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
    }
}

bool VoxelMeshTracker::IsSamePlacement(const RenderScene& scene, uint32 row, const Row& left,
                                       const Row& right) noexcept {
    const bool isGroup = scene.InstanceGroup(row) != nullptr;
    if (!left.tracked || left.generation != right.generation || left.movable != right.movable ||
        static_cast<bool>(left.group) != isGroup || left.mesh != right.mesh ||
        left.sectionKey != right.sectionKey || left.worldOffsetExtent != right.worldOffsetExtent ||
        !(left.localToWorld == right.localToWorld) || !(left.local.center == right.local.center) ||
        !(left.local.extent == right.local.extent)) {
        return false;
    }

    return isGroup || (left.bounds.min == right.bounds.min && left.bounds.max == right.bounds.max);
}

Result<void> VoxelMeshTracker::AddRow(const RenderScene& scene, uint32 row, Row& now) noexcept {
    if (scene.InstanceGroup(row) == nullptr) {
        LayerOf(now).Add(now.bounds);
        return Result<void>::Success();
    }

    auto group = UniquePtr<VoxelMeshGroup>::TryMake(*allocator_, *allocator_);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    now.group = Move(group.Value());
    return UpdateGroup(scene, row, now);
}

void VoxelMeshTracker::RemoveRow(Row& entry) noexcept {
    if (!entry.tracked) {
        return;
    }

    VoxelPageCounts& layer = LayerOf(entry);
    if (!entry.group) {
        layer.Remove(entry.bounds);
    } else {
        const Vec3d origin = entry.localToWorld.GetTranslation();
        const VoxelMeshGroup& known = *entry.group;
        for (uint32 chunk = 0; chunk < known.chunks.Size(); ++chunk) {
            ForEachChunkSlot(chunk, known.chunks[chunk].occupied, [&](uint32 slot) noexcept {
                layer.Remove(PlacedVoxelBox(known.slots[slot], origin));
            });
        }
    }

    entry = Row{};
}

Result<void> VoxelMeshTracker::UpdateGroup(const RenderScene& scene, uint32 row,
                                           Row& entry) noexcept {
    const uint64 frame = scene.LastFrame();
    const RenderInstanceGroup& group = *scene.InstanceGroup(row);
    VoxelMeshGroup& known = *entry.group;
    VoxelPageCounts& layer = LayerOf(entry);
    const Vec3d origin = entry.localToWorld.GetTranslation();
    const uint32 chunkCount = group.ChunkCount();
    for (uint32 chunk = chunkCount; chunk < known.chunks.Size(); ++chunk) {
        ForEachChunkSlot(chunk, known.chunks[chunk].occupied, [&](uint32 slot) noexcept {
            layer.Remove(PlacedVoxelBox(known.slots[slot], origin));
        });
    }

    // 처음 보는 묶음이거나 바뀐 자리의 목록이 모자라면 모든 자리를 본다.
    const bool readsEverySlot =
        known.chunks.IsEmpty() || scene.ApplyCount() > seenApply_ + 1 || group.AllChanged(frame);
    slotScratch_.Clear();
    auto sized = known.chunks.TryResize(chunkCount);
    if (sized) {
        sized = known.slots.TryResize(usize{chunkCount} * InstanceChunkSlots);
    }

    if (sized) {
        sized = slotScratch_.TryResize(chunkCount);
    }

    if (!sized) {
        return sized;
    }

    if (!readsEverySlot) {
        for (const uint32 slot : group.ChangedSlots(frame)) {
            if (slot / InstanceChunkSlots < chunkCount) {
                slotScratch_[slot / InstanceChunkSlots] |= uint64{1} << (slot % InstanceChunkSlots);
            }
        }
    }

    const BoxSphereBounds<double> mesh{entry.local.center, entry.local.extent,
                                       entry.local.sphereRadius};
    const Vec3d pad = Vec3d::Splat(entry.worldOffsetExtent);
    entry.bounds = EmptyVoxelBounds();
    for (uint32 chunk = 0; chunk < chunkCount; ++chunk) {
        VoxelMeshGroup::Chunk& old = known.chunks[chunk];
        VoxelMeshGroup::Chunk now = old;
        now.occupied = group.OccupiedMask(chunk);
        const uint64 touched =
            readsEverySlot ? AllChunkSlots : slotScratch_[chunk] | (old.occupied ^ now.occupied);
        if (touched != 0) {
            HashVoxelChunk(group, chunk, now);
        }

        if (old.occupied == now.occupied && old.shape == now.shape) {
            // 모양은 그대로다. random과 custom data는 재질만 바꾼다.
            if (now.occupied != 0 && old.values != now.values) {
                ForEachChunkSlot(chunk, touched & now.occupied, [&](uint32 slot) noexcept {
                    layer.MarkStale(PlacedVoxelBox(known.slots[slot], origin));
                });
            }
        } else {
            ForEachChunkSlot(chunk, touched & old.occupied, [&](uint32 slot) noexcept {
                layer.Remove(PlacedVoxelBox(known.slots[slot], origin));
            });
            ForEachChunkSlot(chunk, touched & now.occupied, [&](uint32 slot) noexcept {
                const BoxSphereBounds<double> bounds = TransformBoxSphereBounds(
                    mesh, InstanceWorldMatrix(group.Local(slot), entry.localToWorld));
                VoxelMeshGroup::Box& box = known.slots[slot];
                box.min = OutwardFloat3(bounds.origin - bounds.boxExtent - pad - origin, false);
                box.max = OutwardFloat3(bounds.origin + bounds.boxExtent + pad - origin, true);
                layer.Add(PlacedVoxelBox(box, origin));
            });
            VoxelBounds sum = EmptyVoxelBounds();
            ForEachChunkSlot(chunk, now.occupied, [&](uint32 slot) noexcept {
                GrowVoxelBounds(sum, PlacedVoxelBox(known.slots[slot], Vec3d()));
            });
            if (now.occupied != 0) {
                now.box.min = OutwardFloat3(sum.min, false);
                now.box.max = OutwardFloat3(sum.max, true);
            }
        }

        old = now;
        if (now.occupied != 0) {
            GrowVoxelBounds(entry.bounds, PlacedVoxelBox(now.box, origin));
        }
    }

    return Result<void>::Success();
}

void VoxelMeshTracker::MarkRowStale(uint32 row) noexcept {
    if (row >= rows_.Size() || !rows_[row].tracked) {
        return;
    }

    const Row& entry = rows_[row];
    VoxelPageCounts& layer = LayerOf(entry);
    if (!entry.group) {
        layer.MarkStale(entry.bounds);
        return;
    }

    const Vec3d origin = entry.localToWorld.GetTranslation();
    const VoxelMeshGroup& known = *entry.group;
    for (uint32 chunk = 0; chunk < known.chunks.Size(); ++chunk) {
        ForEachChunkSlot(chunk, known.chunks[chunk].occupied, [&](uint32 slot) noexcept {
            layer.MarkStale(PlacedVoxelBox(known.slots[slot], origin));
        });
    }
}

void VoxelMeshTracker::RefillLayer(bool movable) noexcept {
    VoxelPageCounts& layer = layers_[movable ? 1 : 0];
    if (!layer.NeedsRefill()) {
        return;
    }

    for (const Row& entry : rows_) {
        if (!entry.tracked || entry.movable != movable || !layer.WantsRefill(entry.bounds)) {
            continue;
        }

        if (!entry.group) {
            layer.Refill(entry.bounds);
            continue;
        }

        const Vec3d origin = entry.localToWorld.GetTranslation();
        const VoxelMeshGroup& known = *entry.group;
        for (uint32 chunk = 0; chunk < known.chunks.Size(); ++chunk) {
            const VoxelMeshGroup::Chunk& piece = known.chunks[chunk];
            if (piece.occupied == 0 || !layer.WantsRefill(PlacedVoxelBox(piece.box, origin))) {
                continue;
            }

            ForEachChunkSlot(chunk, piece.occupied, [&](uint32 slot) noexcept {
                layer.Refill(PlacedVoxelBox(known.slots[slot], origin));
            });
        }
    }

    layer.FinishRefill();
}

Result<void> VoxelMeshTracker::AppendPageRows(const VoxelBounds& page, bool movable,
                                              Array<uint32>& rows,
                                              VisibleInstances& instances) const noexcept {
    for (uint32 row = 0; row < rows_.Size(); ++row) {
        const Row& entry = rows_[row];
        if (!entry.tracked || entry.movable != movable ||
            !OverlapsVoxelBounds(entry.bounds, page)) {
            continue;
        }

        if (entry.group) {
            const Vec3d origin = entry.localToWorld.GetTranslation();
            const VoxelMeshGroup& known = *entry.group;
            VisibleInstanceGroup drawn;
            drawn.row = row;
            drawn.firstChunk = static_cast<uint32>(instances.chunks.Size());
            for (uint32 chunk = 0; chunk < known.chunks.Size(); ++chunk) {
                const VoxelMeshGroup::Chunk& piece = known.chunks[chunk];
                if (piece.occupied == 0 ||
                    !OverlapsVoxelBounds(PlacedVoxelBox(piece.box, origin), page)) {
                    continue;
                }

                VisibleInstanceChunk added{chunk, drawn.instanceCount, 0};
                ForEachChunkSlot(chunk, piece.occupied, [&](uint32 slot) noexcept {
                    if (OverlapsVoxelBounds(PlacedVoxelBox(known.slots[slot], origin), page)) {
                        added.slots |= uint64{1} << (slot % InstanceChunkSlots);
                    }
                });
                if (added.slots == 0) {
                    continue;
                }

                if (auto pushed = instances.chunks.TryPushBack(added); !pushed) {
                    return pushed;
                }

                ++drawn.chunkCount;
                drawn.instanceCount +=
                    static_cast<uint32>(platform::PlatformMath::PopCount64(piece.occupied));
            }

            if (drawn.chunkCount == 0) {
                continue;
            }

            if (auto pushed = instances.groups.TryPushBack(drawn); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = rows.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
