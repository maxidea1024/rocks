#include <Renderer/ShadowCasterLists.h>

#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

ShadowCasterLists::ShadowCasterLists(Allocator& allocator, const RenderScene& scene,
                                     const PolyteRowSource& polyte) noexcept
    : scene_(&scene), source_(&polyte), staticMeshes_(allocator), movingMeshes_(allocator),
      staticPolyte_(allocator), movingPolyte_(allocator), bins_(allocator) {
}

Result<void> ShadowCasterLists::Begin(bool split, bool usePolyte) noexcept {
    staticMeshes_.Clear();
    movingMeshes_.Clear();
    staticPolyte_.Clear();
    movingPolyte_.Clear();
    split_ = split;
    usePolyte_ = usePolyte && source_->IsActive();
    return usePolyte_ ? bins_.Reset(source_->Bins()) : Result<void>::Success();
}

Result<void> ShadowCasterLists::Add(uint32 row, Array<ShadowStaticCaster>& signatures) noexcept {
    // GPU 행을 기다리는 물체는 다음 프레임에 나타난다. 캐시에 담으면 빠진 채로 남는다.
    const bool moving =
        split_ && (ShadowCasterOftenMoving(*scene_, row) || !source_->HasAllGpuRows(row));
    const uint32 gpuRow = usePolyte_ ? source_->GpuRowOf(row) : NoGpuSceneRow;
    const bool polyte = gpuRow != NoGpuSceneRow;
    uint32 value = row;
    if (polyte) {
        // 그림자만 양면으로 드리우는 물체는 섹션의 단면을 무시한다(보통 메시의 묶음과 같다).
        const bool twoSided = (scene_->Flags(row) & RenderInstanceCastShadowTwoSided) != 0;
        value = gpuRow | (twoSided ? polyte_layout::PolyteDrawsTwoSided : 0u) |
                (scene_->HasUnboundedWorldOffset(row) ? polyte_layout::PolyteAlwaysVisible : 0u);
        bins_.Add(source_->BinsOf(row));
    }

    Array<uint32>& rows = polyte ? (moving ? movingPolyte_ : staticPolyte_)
                                 : (moving ? movingMeshes_ : staticMeshes_);
    if (auto pushed = rows.TryPushBack(value); !pushed) {
        return pushed;
    }

    if (!split_ || moving) {
        return Result<void>::Success();
    }

    return signatures.TryPushBack(ShadowStaticCaster{row, scene_->ShapeFrame(row),
                                                     scene_->MaterialRevision(row),
                                                     polyte ? source_->PageRevisionOf(row) : 0});
}

Result<void> ShadowCasterLists::AppendPolyte(ShadowFrame& frame,
                                             ShadowViewBatches& range) const noexcept {
    range.polyteOffset = static_cast<uint32>(frame.polyteCasters.Size());
    range.polyteBinOffset = static_cast<uint32>(frame.polyteBins.Size());
    if (staticPolyte_.IsEmpty() && movingPolyte_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto appended = frame.polyteCasters.TryAppend(staticPolyte_.View()); !appended) {
        return appended;
    }

    if (auto appended = frame.polyteCasters.TryAppend(movingPolyte_.View()); !appended) {
        return appended;
    }

    if (auto collected = bins_.AppendTo(source_->Bins(), frame.polyteBins); !collected) {
        return collected;
    }

    range.polyteCount = static_cast<uint32>(frame.polyteCasters.Size()) - range.polyteOffset;
    range.polyteStaticCount = split_ ? static_cast<uint32>(staticPolyte_.Size()) : 0u;
    range.polyteBinCount = static_cast<uint32>(frame.polyteBins.Size()) - range.polyteBinOffset;
    return Result<void>::Success();
}

} // namespace rocks::render
