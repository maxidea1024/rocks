#include "RowInstances.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

RowInstances::RowInstances(const RenderScene& scene, const GpuScene& gpuScene,
                           const VisibleInstances* visible, uint32 row, uint32 firstCandidate,
                           bool movingOnly, const RowLod& lod) noexcept
    : group_(scene.InstanceGroup(row)), visible_(visible), row_(row),
      firstCandidate_(firstCandidate), lod_(lod),
      everyMoving_(EveryInstanceHasVelocity(scene, row)) {
    if (movingOnly && !HasInstanceVelocity(scene, row)) {
        return;
    }

    if (group_ != nullptr) {
        rows_ = gpuScene.GroupRowsOf(row);
        movingSlotsOnly_ = movingOnly && !everyMoving_;
        return;
    }

    const uint32 gpuRow = gpuScene.GpuRowOf(row);
    if (gpuRow != NoGpuSceneRow) {
        rows_ = ElementRange{gpuRow, 1};
    }
}

uint64 RowInstances::SlotsOf(uint32 chunk, uint64 wanted, InstanceFacing facing) const noexcept {
    const uint32 firstSlot = chunk * InstanceChunkSlots;
    if (firstSlot >= rows_.count) {
        return 0;
    }

    uint64 slots = group_->OccupiedMask(chunk) & wanted;
    if (lod_.group != nullptr) {
        slots &= lod_.selection->SlotsOf(*lod_.group, chunk, lod_.order);
    }

    if (rows_.count - firstSlot < InstanceChunkSlots) {
        slots &= (uint64{1} << (rows_.count - firstSlot)) - 1;
    }

    if (movingSlotsOnly_) {
        slots &= group_->MovingMask(chunk);
    }

    // primitive의 부호는 행의 컬 방향에 이미 들어 있다. 여기서는 local 부호만 본다.
    switch (facing) {
    case InstanceFacing::Any:
        return slots;
    case InstanceFacing::Upright:
        return slots & ~group_->MirroredMask(chunk, false);
    case InstanceFacing::Mirrored:
        return slots & group_->MirroredMask(chunk, false);
    }

    return slots;
}

uint32 RowInstances::Count(InstanceFacing facing) const noexcept {
    if (group_ == nullptr || rows_.count == 0) {
        return rows_.count;
    }

    uint32 count = 0;
    ForEachDrawnChunk(*group_, visible_, row_, [&](uint32 chunk, uint32, uint64 wanted) noexcept {
        count +=
            static_cast<uint32>(platform::PlatformMath::PopCount64(SlotsOf(chunk, wanted, facing)));
    });
    return count;
}

Result<void> RowInstances::Append(InstanceFacing facing, uint32 count, uint32 candidateGroup,
                                  Array<uint32>& indices,
                                  Array<uint32>* candidates) const noexcept {
    uint32 left = count;
    if (auto reserved = indices.TryEnsureCapacity(indices.Size() + left); !reserved) {
        return reserved;
    }

    if (candidates != nullptr) {
        if (auto reserved = candidates->TryEnsureCapacity(candidates->Size() + left); !reserved) {
            return reserved;
        }
    }

    const auto push = [&](uint32 gpuRow, uint32 instance) noexcept {
        (void)indices.TryPushBack(gpuRow);
        if (candidates != nullptr) {
            (void)candidates->TryPushBack(
                ((firstCandidate_ + instance) & InstanceCandidateIndexMask) | candidateGroup);
        }
    };
    if (group_ == nullptr) {
        if (left != 0) {
            push(rows_.first, 0);
        }

        return Result<void>::Success();
    }

    ForEachDrawnChunk(
        *group_, visible_, row_, [&](uint32 chunk, uint32 firstInstance, uint64 wanted) noexcept {
            const uint64 occupied = group_->OccupiedMask(chunk);
            uint64 slots = left != 0 ? SlotsOf(chunk, wanted, facing) : 0;
            while (slots != 0 && left != 0) {
                const uint32 bit =
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(slots));
                slots &= slots - 1;
                // 후보 순번은 그 chunk의 점유한 자리 가운데 몇 번째인가다(부호·움직임과 무관하다).
                const uint32 rank = static_cast<uint32>(
                    platform::PlatformMath::PopCount64(occupied & ((uint64{1} << bit) - 1)));
                push(rows_.first + chunk * InstanceChunkSlots + bit, firstInstance + rank);
                --left;
            }
        });
    return Result<void>::Success();
}

graphics::CullMode FlippedCull(graphics::CullMode cull) noexcept {
    switch (cull) {
    case graphics::CullMode::Front:
        return graphics::CullMode::Back;
    case graphics::CullMode::Back:
        return graphics::CullMode::Front;
    case graphics::CullMode::None:
        break;
    }

    return cull;
}

uint32 FacingSplitter::CountOf(InstanceFacing facing) noexcept {
    const uint32 index = static_cast<uint32>(facing);
    if ((known_ >> index & 1) == 0) {
        counts_[index] = drawn_->Count(facing);
        known_ |= 1u << index;
    }

    return counts_[index];
}

FacingParts FacingSplitter::Split(graphics::CullMode cull) noexcept {
    FacingParts out;
    if (!drawn_->IsGroup() || cull == graphics::CullMode::None) {
        out.Add(FacingPart{InstanceFacing::Any, cull, CountOf(InstanceFacing::Any)});
        return out;
    }

    out.Add(FacingPart{InstanceFacing::Upright, cull, CountOf(InstanceFacing::Upright)});
    out.Add(
        FacingPart{InstanceFacing::Mirrored, FlippedCull(cull), CountOf(InstanceFacing::Mirrored)});
    return out;
}

FacingParts SplitFacing(const RowInstances& drawn, graphics::CullMode cull) noexcept {
    return FacingSplitter(drawn).Split(cull);
}

uint32 IndexRoom(const Array<uint32>& indices, usize maxIndices) noexcept {
    const usize left = maxIndices > indices.Size() ? maxIndices - indices.Size() : 0;
    return static_cast<uint32>(math::Min<usize>(left, NumericLimits<uint32>::Max()));
}

} // namespace rocks::render
