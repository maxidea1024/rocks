#include <Renderer/VoxelMeshTracker.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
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

// voxel로 만드는 행인가다.
bool IsVoxelizedMeshRow(const RenderScene& scene, uint32 row) noexcept {
    // 입자(53.13절)는 메시 정점이 없다. UE Lumen 장면도 Niagara sprite를 넣지 않는다. 거리장이나
    // 동적 간접 조명에서 뺀 행은 모든 동적 GI 방식에서 빠진다(MRD42).
    constexpr uint32 Excluded = RenderInstanceNoDistanceField | RenderInstanceNoDynamicIndirect;
    if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceVisible) == 0 ||
        (scene.Flags(row) & Excluded) != 0 || scene.Kind(row) == RenderInstanceKind::Particles) {
        return false;
    }

    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (VoxelMeshTracker::IsVoxelizedItem(item)) {
            return true;
        }
    }

    return false;
}

VoxelBounds ChunkVoxelBounds(const InstanceChunk& chunk, const Vec3d& origin) noexcept {
    return VoxelBounds{
        origin + Vec3d(chunk.relativeMin.x, chunk.relativeMin.y, chunk.relativeMin.z),
        origin + Vec3d(chunk.relativeMax.x, chunk.relativeMax.y, chunk.relativeMax.z)};
}

} // namespace

VoxelMeshTracker::VoxelMeshTracker(Allocator& allocator) noexcept
    : rows_(allocator), pieces_(allocator), nextRows_(allocator), nextPieces_(allocator),
      occupied_(allocator), movingOccupied_(allocator), changes_(allocator),
      chunkScratch_(allocator) {
}

bool VoxelMeshTracker::IsVoxelizedItem(const DrawItemKey& item) noexcept {
    return item.pass == MeshPass::PositionDepth || item.pass == MeshPass::MaterialDepth;
}

void VoxelMeshTracker::ClearResults() noexcept {
    occupied_.Clear();
    movingOccupied_.Clear();
    changes_.Clear();
}

void VoxelMeshTracker::Clear() noexcept {
    rows_.Clear();
    pieces_.Clear();
    ClearResults();
    seenFrame_ = 0;
    seenApply_ = 0;
}

Result<void> VoxelMeshTracker::Update(const RenderScene& scene) noexcept {
    if (auto read = ReadScene(scene); !read) {
        ClearResults();
        return read;
    }

    // 다음 Update가 용량을 다시 쓰도록 맞바꾼다.
    Array<Row> oldRows = Move(rows_);
    rows_ = Move(nextRows_);
    nextRows_ = Move(oldRows);
    Array<Piece> oldPieces = Move(pieces_);
    pieces_ = Move(nextPieces_);
    nextPieces_ = Move(oldPieces);
    seenFrame_ = scene.LastFrame();
    seenApply_ = scene.ApplyCount();
    return Result<void>::Success();
}

Result<void> VoxelMeshTracker::ReadScene(const RenderScene& scene) noexcept {
    ClearResults();
    nextRows_.Clear();
    nextPieces_.Clear();
    const uint32 rowCount = scene.RowCount();
    if (auto reserved = nextRows_.TryEnsureCapacity(rowCount); !reserved) {
        return reserved;
    }

    const Row absent;
    const usize tracked = math::Max(static_cast<usize>(rowCount), rows_.Size());
    for (usize index = 0; index < tracked; ++index) {
        const uint32 row = static_cast<uint32>(index);
        const Row& before = index < rows_.Size() ? rows_[index] : absent;
        Row after;
        if (row < rowCount && IsVoxelizedMeshRow(scene, row)) {
            if (auto read = ReadRow(scene, row, before, after); !read) {
                return read;
            }

            if (auto pushed = PushOccupied(after); !pushed) {
                return pushed;
            }
        }

        if (auto compared = Compare(before, after); !compared) {
            return compared;
        }

        if (row < rowCount) {
            (void)nextRows_.TryPushBack(after);
        }
    }

    return Result<void>::Success();
}

Result<void> VoxelMeshTracker::ReadRow(const RenderScene& scene, uint32 row, const Row& before,
                                       Row& out) noexcept {
    out.tracked = true;
    out.localToWorld = scene.LocalToWorld(row);
    out.mesh = scene.Mesh(row);
    out.generation = scene.Generation(row);
    out.movable = (scene.Flags(row) & RenderInstanceMovable) != 0;
    out.firstPiece = nextPieces_.Size();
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

    if (const RenderInstanceGroup* group = scene.InstanceGroup(row); group != nullptr) {
        out.isGroup = true;
        return ReadGroup(scene, row, *group, before, out);
    }

    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    out.bounds = VoxelBounds{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
    out.pieceCount = 1;
    Piece piece;
    piece.bounds = out.bounds;
    piece.occupied = 1;
    return nextPieces_.TryPushBack(piece);
}

Result<void> VoxelMeshTracker::ReadGroup(const RenderScene& scene, uint32 row,
                                         const RenderInstanceGroup& group, const Row& before,
                                         Row& out) noexcept {
    const uint64 frame = scene.LastFrame();
    const uint32 chunkCount = group.ChunkCount();
    const Vec3d origin = out.localToWorld.GetTranslation();
    out.bounds = EmptyVoxelBounds();
    out.pieceCount = chunkCount;
    if (auto reserved = nextPieces_.TryEnsureCapacity(nextPieces_.Size() + chunkCount); !reserved) {
        return reserved;
    }

    // 묶음의 바뀐 자리 목록은 마지막 적용 한 번의 것이다. 그 앞의 적용을 보지 못했으면 이 행이 그
    // 사이에 바뀌었는지만 알고, 바뀌었으면 모든 chunk의 해시를 다시 구한다.
    const bool remembered = before.tracked && before.isGroup && before.generation == out.generation;
    const bool consecutive = scene.ApplyCount() <= seenApply_ + 1;
    const bool changed =
        scene.DirtyFrame(row) > seenFrame_ && (!consecutive || group.HasUpdate(frame));
    const bool readEvery = !remembered || (changed && (!consecutive || group.AllChanged(frame)));
    chunkScratch_.Clear();
    if (auto sized = chunkScratch_.TryResize(chunkCount); !sized) {
        return sized;
    }

    if (changed && !readEvery) {
        for (const uint32 slot : group.ChangedSlots(frame)) {
            if (slot / InstanceChunkSlots < chunkCount) {
                chunkScratch_[slot / InstanceChunkSlots] = 1;
            }
        }
    }

    for (uint32 chunk = 0; chunk < chunkCount; ++chunk) {
        Piece piece;
        piece.occupied = group.OccupiedMask(chunk);
        if (piece.occupied == 0) {
            (void)nextPieces_.TryPushBack(piece);
            continue;
        }

        const Piece* old =
            !readEvery && chunk < before.pieceCount ? &pieces_[before.firstPiece + chunk] : nullptr;
        if (old != nullptr && chunkScratch_[chunk] == 0 && old->occupied == piece.occupied) {
            piece.shape = old->shape;
            piece.values = old->values;
        } else {
            piece.shape = VoxelMeshHashOffset;
            piece.values = VoxelMeshHashOffset;
            for (uint64 left = piece.occupied; left != 0; left &= left - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots +
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
                for (const auto& column : group.Local(slot).columns) {
                    for (const float value : column) {
                        piece.shape = MixVoxelMeshHash(piece.shape, value);
                    }
                }

                piece.values = MixVoxelMeshHash(piece.values, group.Random(slot));
                for (const float value : group.CustomData(slot)) {
                    piece.values = MixVoxelMeshHash(piece.values, value);
                }
            }
        }

        // 상자는 늘 새로 읽는다(primitive가 움직였거나 메시 상자가 바뀌었을 수 있다).
        piece.bounds = ChunkVoxelBounds(group.Chunk(chunk), origin);
        GrowVoxelBounds(out.bounds, piece.bounds);
        (void)nextPieces_.TryPushBack(piece);
    }

    return Result<void>::Success();
}

Result<void> VoxelMeshTracker::Compare(const Row& before, const Row& after) noexcept {
    if (!before.tracked && !after.tracked) {
        return Result<void>::Success();
    }

    const auto push = [this](const Piece& piece, bool movable, bool onlyMaterial) noexcept {
        return piece.occupied == 0
                   ? Result<void>::Success()
                   : changes_.TryPushBack(VoxelMeshChange{piece.bounds, movable, onlyMaterial});
    };

    // 행 전체에 걸리는 값이 바뀌면 옛 조각은 옛 층에서, 새 조각은 새 층에서 모두 다시
    // 만든다(36.6c절).
    const bool whole = before.tracked != after.tracked || before.movable != after.movable ||
                       before.isGroup != after.isGroup || before.mesh != after.mesh ||
                       before.sectionKey != after.sectionKey ||
                       !(before.localToWorld == after.localToWorld);
    const bool materials = before.materialKey != after.materialKey;
    const Piece absent;
    const uint32 count = math::Max(before.pieceCount, after.pieceCount);
    for (uint32 index = 0; index < count; ++index) {
        const Piece& old = index < before.pieceCount ? pieces_[before.firstPiece + index] : absent;
        const Piece& now =
            index < after.pieceCount ? nextPieces_[after.firstPiece + index] : absent;
        if (!whole && old.occupied == now.occupied && old.shape == now.shape) {
            if (materials || old.values != now.values) {
                if (auto pushed = push(now, after.movable, true); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (auto pushed = push(old, before.movable, false); !pushed) {
            return pushed;
        }

        if (auto pushed = push(now, after.movable, false); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> VoxelMeshTracker::PushOccupied(const Row& row) noexcept {
    Array<VoxelBounds>& layer = row.movable ? movingOccupied_ : occupied_;
    for (uint32 index = 0; index < row.pieceCount; ++index) {
        const Piece& piece = nextPieces_[row.firstPiece + index];
        if (piece.occupied == 0) {
            continue;
        }

        if (auto pushed = layer.TryPushBack(piece.bounds); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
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

        if (entry.isGroup) {
            VisibleInstanceGroup drawn;
            drawn.row = row;
            drawn.firstChunk = static_cast<uint32>(instances.chunks.Size());
            for (uint32 chunk = 0; chunk < entry.pieceCount; ++chunk) {
                const Piece& piece = pieces_[entry.firstPiece + chunk];
                if (piece.occupied == 0 || !OverlapsVoxelBounds(piece.bounds, page)) {
                    continue;
                }

                if (auto pushed = instances.chunks.TryPushBack(
                        VisibleInstanceChunk{chunk, drawn.instanceCount});
                    !pushed) {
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
