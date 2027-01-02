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
    const usize firstIndex = indices.Size();
    const usize firstListed = candidates != nullptr ? candidates->Size() : 0;
    auto indexRoom = indices.TryAppendUninitialized(count);
    if (!indexRoom) {
        return Result<void>::Failure(indexRoom.Error());
    }

    uint32* candidateOut = nullptr;
    if (candidates != nullptr) {
        auto candidateRoom = candidates->TryAppendUninitialized(count);
        if (!candidateRoom) {
            (void)indices.TryResize(firstIndex);
            return Result<void>::Failure(candidateRoom.Error());
        }

        candidateOut = candidateRoom.Value().Data();
    }

    // 인스턴스마다 도는 안쪽 반복이라 배열의 크기와 용량을 다시 보지 않고 늘린 자리에 바로 쓴다.
    uint32* const indexOut = indexRoom.Value().Data();
    uint32 written = 0;
    const auto write = [&](uint32 gpuRow, uint32 instance) noexcept {
        indexOut[written] = gpuRow;
        if (candidateOut != nullptr) {
            candidateOut[written] =
                ((firstCandidate_ + instance) & InstanceCandidateIndexMask) | candidateGroup;
        }

        ++written;
    };
    if (group_ == nullptr) {
        if (count != 0) {
            write(rows_.first, 0);
        }
    } else {
        ForEachDrawnChunk(
            *group_, visible_, row_,
            [&](uint32 chunk, uint32 firstInstance, uint64 wanted) noexcept {
                if (written == count) {
                    return;
                }

                const uint32 firstRow = rows_.first + chunk * InstanceChunkSlots;
                const uint64 occupied = group_->OccupiedMask(chunk);
                const uint64 slots = SlotsOf(chunk, wanted, facing);
                if (slots == AllChunkSlots && count - written >= InstanceChunkSlots) {
                    // 꽉 찬 chunk는 자리 번호가 곧 순번이다.
                    for (uint32 slot = 0; slot < InstanceChunkSlots; ++slot) {
                        write(firstRow + slot, firstInstance + slot);
                    }

                    return;
                }

                for (uint64 rest = slots; rest != 0 && written != count; rest &= rest - 1) {
                    const uint32 bit =
                        static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(rest));
                    // 후보 순번은 그 chunk의 점유한 자리 가운데 몇 번째인가다(부호·움직임과
                    // 무관하다).
                    const uint32 rank = static_cast<uint32>(
                        platform::PlatformMath::PopCount64(occupied & ((uint64{1} << bit) - 1)));
                    write(firstRow + bit, firstInstance + rank);
                }
            });
    }

    // count가 Count(facing)을 넘지 않으면 모두 썼다. 줄이는 것은 실패하지 않는다.
    (void)indices.TryResize(firstIndex + written);
    if (candidates != nullptr) {
        (void)candidates->TryResize(firstListed + written);
    }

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
