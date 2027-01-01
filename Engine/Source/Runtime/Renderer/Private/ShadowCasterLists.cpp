#include <Renderer/ShadowCasterLists.h>

#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceLodSelection.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Shared/PolyteCullLayout.h>

#include "RowInstances.h"

namespace rocks::render {

ShadowCasterLists::ShadowCasterLists(Allocator& allocator, const RenderScene& scene,
                                     const PolyteRowSource& polyte) noexcept
    : scene_(&scene), source_(&polyte), staticMeshes_(allocator), movingMeshes_(allocator),
      staticPolyte_(allocator), movingPolyte_(allocator), bins_(allocator) {
}

Result<void> ShadowCasterLists::Begin(bool split, bool usePolyte,
                                      const InstanceLodSelection* lods) noexcept {
    staticMeshes_.Clear();
    movingMeshes_.Clear();
    staticPolyte_.Clear();
    movingPolyte_.Clear();
    split_ = split;
    usePolyte_ = usePolyte && source_->IsActive();
    lods_ = lods;
    return usePolyte_ ? bins_.Reset(source_->Bins()) : Result<void>::Success();
}

Result<void> ShadowCasterLists::Add(uint32 row, Array<ShadowStaticCaster>& signatures) noexcept {
    const bool polyte = usePolyte_ && source_->Draws(row);
    // Polyte는 cluster마다 고르므로 묶음의 LOD를 읽지 않는다.
    const InstanceGroupLods* const lods =
        lods_ != nullptr && !polyte && scene_->InstanceGroup(row) != nullptr ? lods_->Find(row)
                                                                             : nullptr;
    // GPU 행을 기다리는 물체는 다음 프레임에 나타난다. 캐시에 담으면 빠진 채로 남는다. LOD가 바뀌고
    // 있는 묶음을 담으면 카메라가 걷는 동안 캐시 전체를 매 프레임 다시 그린다.
    const bool moving =
        split_ && (ShadowCasterOftenMoving(*scene_, row) || !source_->HasAllGpuRows(row) ||
                   (lods != nullptr && !lods_->IsSettled(*lods)));
    if (polyte) {
        bins_.Add(source_->BinsOf(row));
    }

    Array<uint32>& rows = polyte ? (moving ? movingPolyte_ : staticPolyte_)
                                 : (moving ? movingMeshes_ : staticMeshes_);
    if (auto pushed = rows.TryPushBack(row); !pushed) {
        return pushed;
    }

    if (!split_ || moving) {
        return Result<void>::Success();
    }

    return signatures.TryPushBack(ShadowStaticCaster{
        row, scene_->ShapeFrame(row), scene_->MaterialRevision(row),
        polyte ? source_->PageRevisionOf(row) : 0, lods != nullptr ? lods->hash : 0});
}

Result<void> ShadowCasterLists::AppendInstances(const DrawRows& rows,
                                                Array<uint32>& out) const noexcept {
    for (const uint32 row : rows.rows) {
        const RowInstances drawn(*scene_, source_->GetGpuScene(), rows.instances, row, 0, false);
        if (auto reserved = out.TryEnsureCapacity(out.Size() + drawn.Count(InstanceFacing::Any));
            !reserved) {
            return reserved;
        }

        // 그림자만 양면으로 드리우는 물체는 섹션의 단면을 무시한다(보통 메시의 묶음과 같다).
        const bool twoSided = (scene_->Flags(row) & RenderInstanceCastShadowTwoSided) != 0;
        const uint32 flags =
            polyte_layout::PolyteDrawsShadow |
            (twoSided ? polyte_layout::PolyteDrawsTwoSided : 0u) |
            (scene_->HasUnboundedWorldOffset(row) ? polyte_layout::PolyteAlwaysVisible : 0u);
        drawn.ForEach([&](uint32 gpuRow, bool) noexcept { (void)out.TryPushBack(gpuRow | flags); });
    }

    return Result<void>::Success();
}

Result<void> ShadowCasterLists::AppendPolyte(const VisibleInstances& staticInstances,
                                             const VisibleInstances& movingInstances,
                                             ShadowFrame& frame,
                                             ShadowViewBatches& range) const noexcept {
    range.polyteOffset = static_cast<uint32>(frame.polyteCasters.Size());
    range.polyteBinOffset = static_cast<uint32>(frame.polyteBins.Size());
    if (staticPolyte_.IsEmpty() && movingPolyte_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto appended =
            AppendInstances(DrawRows(staticPolyte_.View(), &staticInstances), frame.polyteCasters);
        !appended) {
        return appended;
    }

    const uint32 staticCount = static_cast<uint32>(frame.polyteCasters.Size()) - range.polyteOffset;
    if (auto appended =
            AppendInstances(DrawRows(movingPolyte_.View(), &movingInstances), frame.polyteCasters);
        !appended) {
        return appended;
    }

    if (auto collected = bins_.AppendTo(source_->Bins(), frame.polyteBins); !collected) {
        return collected;
    }

    range.polyteCount = static_cast<uint32>(frame.polyteCasters.Size()) - range.polyteOffset;
    range.polyteStaticCount = split_ ? staticCount : 0u;
    range.polyteBinCount = static_cast<uint32>(frame.polyteBins.Size()) - range.polyteBinOffset;
    return Result<void>::Success();
}

} // namespace rocks::render
