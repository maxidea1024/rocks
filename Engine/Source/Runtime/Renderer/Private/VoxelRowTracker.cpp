#include <Renderer/VoxelRowTracker.h>

#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VoxelRowMotion.h>

namespace rocks::render {

namespace {

void MarkLevels(const VoxelBounds& bounds, VoxelLayer layer, VoxelClipmap& clipmap) noexcept {
    for (uint32 level = 0; level < clipmap.Settings().levels; ++level) {
        clipmap.MarkDirty(layer, level, bounds.min, bounds.max);
    }
}

} // namespace

void FillVoxelRowMesh(const RenderScene& scene, uint32 row, const RenderMesh& mesh,
                      VoxelRowPose& pose) noexcept {
    pose.local = mesh.bounds;
    pose.vertexFrame = mesh.hasDynamicVertices ? scene.ShapeFrame(row) : uint64{0};
}

VoxelRowTracker::VoxelRowTracker(Allocator& allocator) noexcept
    : rows_(allocator), anchors_(allocator), freeAnchors_(allocator) {
}

void VoxelRowTracker::Reset() noexcept {
    rows_.Clear();
    anchors_.Clear();
    freeAnchors_.Clear();
}

bool VoxelRowTracker::NeedsTrack(const RenderScene& scene, uint32 row, uint64 seenSceneFrame,
                                 bool materialsChanged) const noexcept {
    return materialsChanged || !IsTracked(row) || MaterialPending(row) ||
           scene.DirtyFrame(row) > seenSceneFrame || scene.ShapeFrame(row) > seenSceneFrame ||
           rows_[row].pose.indirectStamp != scene.IndirectStamp(row);
}

void VoxelRowTracker::MarkAll(const Row& row, VoxelClipmap& clipmap) const noexcept {
    if (row.anchors == NoAnchors) {
        MarkLevels(row.pose.bounds, row.pose.layer, clipmap);
        return;
    }

    for (uint32 level = 0; level < clipmap.Settings().levels; ++level) {
        const VoxelBounds& bounds = anchors_[row.anchors].levels[level].bounds;
        clipmap.MarkDirty(row.pose.layer, level, bounds.min, bounds.max);
    }
}

Result<void> VoxelRowTracker::EnsureAnchors(Row& row) noexcept {
    if (row.anchors != NoAnchors) {
        return Result<void>::Success();
    }

    uint32 index = static_cast<uint32>(anchors_.Size());
    if (!freeAnchors_.IsEmpty()) {
        index = freeAnchors_.TryPopBack().Value();
    } else {
        // 돌려줄 자리를 미리 잡아 반환이 실패하지 않게 한다.
        if (auto reserved = freeAnchors_.TryEnsureCapacity(anchors_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto pushed = anchors_.TryPushBack(Anchors{}); !pushed) {
            return pushed;
        }
    }

    for (Anchor& anchor : anchors_[index].levels) {
        anchor = Anchor{row.pose.localToWorld, row.pose.bounds};
    }

    row.anchors = index;
    return Result<void>::Success();
}

void VoxelRowTracker::ReleaseAnchors(Row& row) noexcept {
    if (row.anchors != NoAnchors) {
        (void)freeAnchors_.TryPushBack(row.anchors);
        row.anchors = NoAnchors;
    }
}

Result<void> VoxelRowTracker::Track(uint32 row, const VoxelRowPose* pose,
                                    VoxelClipmap& clipmap) noexcept {
    if (row >= rows_.Size()) {
        if (pose == nullptr) {
            return Result<void>::Success();
        }

        if (auto sized = rows_.TryResize(static_cast<usize>(row) + 1); !sized) {
            return sized;
        }
    }

    Row& entry = rows_[row];
    const bool replaced = pose == nullptr || !entry.tracked || !(entry.pose.mesh == pose->mesh) ||
                          entry.pose.sectionKey != pose->sectionKey ||
                          entry.pose.vertexFrame != pose->vertexFrame ||
                          entry.pose.layer != pose->layer;
    const bool recolored = !replaced && entry.pose.materialKey != pose->materialKey;
    const bool due = recolored && frame_ - entry.materialFrame >= VoxelRowMaterialInterval;
    entry.materialPending = recolored && !due;
    if (due) {
        entry.materialFrame = frame_;
    }

    if (replaced || due) {
        // 옛 상자는 옛 층에서, 새 상자는 새 층에서 다시 만든다.
        if (entry.tracked) {
            MarkAll(entry, clipmap);
            ReleaseAnchors(entry);
        }

        entry.tracked = pose != nullptr;
        if (pose != nullptr) {
            entry.pose = *pose;
            MarkLevels(pose->bounds, pose->layer, clipmap);
        }

        return Result<void>::Success();
    }

    entry.pose.indirectStamp = pose->indirectStamp;
    if (entry.pose.localToWorld == pose->localToWorld) {
        return Result<void>::Success();
    }

    if (auto anchored = EnsureAnchors(entry); !anchored) {
        return anchored;
    }

    // 미룬 머티리얼 변경은 다음에 다시 비교한다.
    const uint64 materialKey = entry.pose.materialKey;
    entry.pose = *pose;
    entry.pose.materialKey = materialKey;
    Anchors& anchors = anchors_[entry.anchors];
    for (uint32 level = 0; level < clipmap.Settings().levels; ++level) {
        Anchor& anchor = anchors.levels[level];
        const double limit = VoxelSizeOfLevel(clipmap.Settings(), level) * VoxelRowMoveThreshold;
        if (VoxelRowMovement(anchor.localToWorld, pose->localToWorld, pose->local) <= limit) {
            continue;
        }

        clipmap.MarkDirty(pose->layer, level, anchor.bounds.min, anchor.bounds.max);
        clipmap.MarkDirty(pose->layer, level, pose->bounds.min, pose->bounds.max);
        anchor = Anchor{pose->localToWorld, pose->bounds};
    }

    return Result<void>::Success();
}

} // namespace rocks::render
