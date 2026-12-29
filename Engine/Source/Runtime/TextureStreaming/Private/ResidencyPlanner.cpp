#include "ResidencyMath.h"

#include <Base/InitializerList.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>

namespace rocks::streaming {

namespace {

using detail::PlannedTexture;
using detail::PlannedUse;
using detail::PlannedViewpoint;
using detail::UseDemand;

// 사용 기록 하나의 계산은 가볍다. worker 하나가 한 번에 맡는 기록 수다.
constexpr usize UsesPerBatch = 1024;

bool IsPositiveFinite(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

bool AreSettingsValid(const ResidencySettings& settings) noexcept {
    return settings.framesPerUpdate > 0 && settings.temporaryBytes > 0 &&
           IsPositiveFinite(settings.hiddenScale) && settings.hiddenScale <= 1.0f &&
           IsPositiveFinite(settings.maxHiddenBoost) &&
           math::IsFinite(settings.maxEffectiveScreenSize) &&
           settings.maxEffectiveScreenSize >= 0.0f && settings.priorityDecayFrames > 0;
}

bool IsUseValid(const TextureUseDesc& desc) noexcept {
    const bool factorValid = math::IsFinite(desc.texelFactor) && desc.texelFactor >= 0.0f;
    const bool boundsValid =
        desc.bounds.IsValid() && math::IsFinite(desc.boundsMargin) && desc.boundsMargin >= 0.0f;
    switch (desc.kind) {
    case StreamingUseKind::FixedSize:
        return factorValid;
    case StreamingUseKind::Distance:
    case StreamingUseKind::FullMips:
    case StreamingUseKind::Unsized:
        return factorValid && boundsValid;
    }

    return false;
}

bool IsViewpointValid(const StreamingViewpoint& viewpoint) noexcept {
    return viewpoint.position.IsFinite() && IsPositiveFinite(viewpoint.sampleWidth) &&
           IsPositiveFinite(viewpoint.boost) && math::IsFinite(viewpoint.fixedDistance) &&
           viewpoint.fixedDistance >= 0.0f &&
           (viewpoint.frustum.planeCount == 0 || viewpoint.frustum.IsValid());
}

// 관찰 지점의 화면 크기를 구한다. 계수가 화면 절반을 기준으로 하므로 0.5를 곱한다. planes는 옮겨
// 적은 절두체의 평면이다.
PlannedViewpoint PlanViewpoint(const StreamingViewpoint& viewpoint,
                               Span<const Plane<double>> planes,
                               const ResidencySettings& settings) noexcept {
    const float width = settings.maxEffectiveScreenSize > 0.0f
                            ? math::Min(settings.maxEffectiveScreenSize, viewpoint.sampleWidth)
                            : viewpoint.sampleWidth;
    const double hiddenBoost = math::Min(viewpoint.boost, settings.maxHiddenBoost);
    return PlannedViewpoint{.position = viewpoint.position,
                            .screenSize = static_cast<double>(width) * 0.5 * hiddenBoost,
                            .visibleBoost = static_cast<double>(viewpoint.boost) / hiddenBoost,
                            .fixedDistance = viewpoint.fixedDistance,
                            .world = viewpoint.world,
                            .planes = planes};
}

void ClearDemand(PlannedTexture& texture) noexcept {
    texture.hiddenSize = 0.0;
    texture.visibleSize = 0.0;
    texture.fixedSize = 0.0;
    texture.unseenFrames = detail::NeverSeenFrames;
    texture.unsizedUnseenFrames = detail::NeverSeenFrames;
    texture.useCount = 0;
    texture.hasSizedUse = false;
    texture.hasUnmeasuredUse = false;
    texture.hasUnmeasuredUnsizedUse = false;
    texture.needsAllMips = false;
    texture.showsAllMips = false;
    texture.loadsFully = false;
}

} // namespace

ResidencyPlanner::ResidencyPlanner(Allocator& allocator) noexcept
    : textures_(allocator), uses_(allocator), changedTextures_(allocator), changedUses_(allocator),
      plannedTextures_(allocator), plannedUses_(allocator), demands_(allocator),
      viewpoints_(allocator), frustumPlanes_(allocator), order_(allocator), pins_(allocator),
      pinResults_(allocator), pinOrder_(allocator), streamOuts_(allocator), streamIns_(allocator),
      cancellations_(allocator) {
}

ResidencyPlanner::~ResidencyPlanner() noexcept = default;

// ---- 설정 ----

Result<void> ResidencyPlanner::SetSettings(const ResidencySettings& settings) noexcept {
    if (!AreSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    settings_ = settings;
    return Result<void>::Success();
}

// ---- 텍스처 ----

Result<void> ResidencyPlanner::CheckTexture(const StreamingTextureDesc& desc,
                                            uint32 residentMips) const noexcept {
    if (auto valid = ValidateStreamingTextureDesc(desc); !valid) {
        return valid;
    }

    if (residentMips < desc.residentTailMips || residentMips > desc.mipCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

ResidencyPlanner::TextureRow*
ResidencyPlanner::FindTexture(StreamingTextureHandle texture) noexcept {
    return textures_.Find(texture.slot);
}

Result<StreamingTextureHandle> ResidencyPlanner::AddTexture(const StreamingTextureDesc& desc,
                                                            uint32 residentMips) noexcept {
    using Added = Result<StreamingTextureHandle>;
    if (auto valid = CheckTexture(desc, residentMips); !valid) {
        return Added::Failure(valid.Error());
    }

    // 자리 번호로 함께 쓰는 배열을 먼저 늘린다. 뒤가 실패해도 남는 칸은 비어 있는 것과 같다.
    const usize required =
        textures_.FreeSlotCount() > 0 ? textures_.SlotCount() : textures_.SlotCount() + 1;
    if (plannedTextures_.Size() < required) {
        if (auto grown = plannedTextures_.TryResize(required); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    if (changedTextures_.Size() < required) {
        if (auto grown = changedTextures_.TryResize(required); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    TextureRow row;
    row.desc = desc;
    row.residentMips = residentMips;
    row.requestedMips = residentMips;
    auto slot = textures_.TryAdd(row);
    if (!slot) {
        return Added::Failure(slot.Error());
    }

    changedTextures_[slot.Value().index] = true;
    return Added::Success(StreamingTextureHandle{slot.Value()});
}

Result<void> ResidencyPlanner::UpdateTexture(StreamingTextureHandle texture,
                                             const StreamingTextureDesc& desc) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto valid = CheckTexture(desc, row->residentMips); !valid) {
        return valid;
    }

    if (row->requestedMips < desc.residentTailMips || row->requestedMips > desc.mipCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (row->desc.revision != desc.revision) {
        row->failedMips = 0;
        row->failedOutMips = 0;
    }

    row->desc = desc;
    changedTextures_[texture.slot.index] = true;
    return Result<void>::Success();
}

Result<void> ResidencyPlanner::ReplaceTexture(StreamingTextureHandle texture,
                                              const StreamingTextureDesc& desc,
                                              uint32 residentMips) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (row->desc.revision == desc.revision) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = CheckTexture(desc, residentMips); !valid) {
        return valid;
    }

    row->desc = desc;
    row->residentMips = residentMips;
    row->requestedMips = residentMips;
    row->failedMips = 0;
    row->failedOutMips = 0;
    row->memoryLimit = {};
    changedTextures_[texture.slot.index] = true;
    return Result<void>::Success();
}

Result<void> ResidencyPlanner::RemoveTexture(StreamingTextureHandle texture) noexcept {
    if (FindTexture(texture) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    PlannedTexture& planned = plannedTextures_[texture.slot.index];
    if (planned.listed) {
        const auto removeRequest = [texture](Array<MipTransferRequest>& requests) noexcept {
            for (usize index = 0; index < requests.Size(); ++index) {
                if (requests[index].texture == texture) {
                    (void)requests.TryRemoveAt(index);
                    return;
                }
            }
        };
        removeRequest(streamOuts_);
        removeRequest(streamIns_);
        for (usize index = 0; index < cancellations_.Size(); ++index) {
            if (cancellations_[index] == texture) {
                (void)cancellations_.TryRemoveAt(index);
                break;
            }
        }
    }

    planned.alive = false;
    planned.listed = false;
    planned.resultGeneration = 0;
    return textures_.TryRemove(texture.slot);
}

Result<void> ResidencyPlanner::SetResidency(StreamingTextureHandle texture, uint32 residentMips,
                                            uint32 requestedMips) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 tail = row->desc.residentTailMips;
    const uint32 count = row->desc.mipCount;
    if (residentMips < tail || residentMips > count || requestedMips < tail ||
        requestedMips > count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 전송이 성공했으면 메모리 사정이 달라진 것이다.
    if (row->residentMips != residentMips) {
        row->failedOutMips = 0;
    }

    row->residentMips = residentMips;
    row->requestedMips = requestedMips;
    changedTextures_[texture.slot.index] = true;
    return Result<void>::Success();
}

Result<void> ResidencyPlanner::ReportFailure(StreamingTextureHandle texture, uint32 mips) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (mips == row->residentMips || mips < row->desc.residentTailMips ||
        mips > row->desc.mipCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32& failed = mips > row->residentMips ? row->failedMips : row->failedOutMips;
    if (failed == 0 || mips < failed) {
        failed = mips;
        changedTextures_[texture.slot.index] = true;
    }

    return Result<void>::Success();
}

Result<void> ResidencyPlanner::SetMemoryLimit(StreamingTextureHandle texture,
                                              const TextureMemoryLimit& limit) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (limit.maxMips != 0 &&
        (limit.maxMips < row->desc.residentTailMips || limit.maxMips > row->desc.mipCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row->memoryLimit = limit;
    changedTextures_[texture.slot.index] = true;
    return Result<void>::Success();
}

Result<void> ResidencyPlanner::ClearFailures(StreamingTextureHandle texture) noexcept {
    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    row->failedMips = 0;
    row->failedOutMips = 0;
    changedTextures_[texture.slot.index] = true;
    return Result<void>::Success();
}

void ResidencyPlanner::ClearAllFailures() noexcept {
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        TextureRow* row = textures_.FindAt(index);
        if (row != nullptr && (row->failedMips != 0 || row->failedOutMips != 0)) {
            row->failedMips = 0;
            row->failedOutMips = 0;
            changedTextures_[index] = true;
        }
    }
}

// ---- 사용 기록 ----

Result<TextureUseHandle> ResidencyPlanner::AddUse(StreamingTextureHandle texture,
                                                  const TextureUseDesc& desc) noexcept {
    using Added = Result<TextureUseHandle>;
    if (!IsUseValid(desc)) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    TextureRow* row = FindTexture(texture);
    if (row == nullptr) {
        return Added::Failure(ErrorCode::StaleHandle);
    }

    const usize required = uses_.FreeSlotCount() > 0 ? uses_.SlotCount() : uses_.SlotCount() + 1;
    if (plannedUses_.Size() < required) {
        if (auto grown = plannedUses_.TryResize(required); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    if (demands_.Size() < required) {
        if (auto grown = demands_.TryResize(required); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    if (changedUses_.Size() < required) {
        if (auto grown = changedUses_.TryResize(required); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    auto slot = uses_.TryAdd(UseRow{.desc = desc, .texture = texture, .nextUse = row->firstUse});
    if (!slot) {
        return Added::Failure(slot.Error());
    }

    const uint32 index = slot.Value().index;
    if (row->firstUse != NoUse) {
        uses_.FindAt(row->firstUse)->previousUse = index;
    }

    row->firstUse = index;
    ++row->useCount;
    // 진행 중인 계산은 이 기록을 모르므로, 텍스처를 내리지 않아야 한다는 것만 알린다.
    plannedTextures_[texture.slot.index].usesAddedCycle = cycle_;
    changedUses_[index] = true;
    return Added::Success(TextureUseHandle{slot.Value()});
}

Result<void> ResidencyPlanner::UpdateUse(TextureUseHandle use,
                                         const TextureUseDesc& desc) noexcept {
    if (!IsUseValid(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    UseRow* row = uses_.Find(use.slot);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    row->desc = desc;
    changedUses_[use.slot.index] = true;
    return Result<void>::Success();
}

Result<void> ResidencyPlanner::RemoveUse(TextureUseHandle use) noexcept {
    const UseRow* row = uses_.Find(use.slot);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 텍스처가 먼저 사라졌어도 남은 기록끼리의 이음은 맞춰 둔다.
    if (row->nextUse != NoUse) {
        uses_.FindAt(row->nextUse)->previousUse = row->previousUse;
    }

    if (row->previousUse != NoUse) {
        uses_.FindAt(row->previousUse)->nextUse = row->nextUse;
    }

    PlannedUse& plannedUse = plannedUses_[use.slot.index];
    if (TextureRow* texture = FindTexture(row->texture); texture != nullptr) {
        PlannedTexture& planned = plannedTextures_[row->texture.slot.index];
        if (texture->firstUse == use.slot.index) {
            texture->firstUse = row->nextUse;
        }

        --texture->useCount;
        // 이 기록의 요구를 이미 모았으면 그 텍스처를 다시 모은다.
        planned.usesStale =
            planned.usesStale || (plannedUse.alive && use.slot.index < gatheredUses_);
    }

    plannedUse.alive = false;
    return uses_.TryRemove(use.slot);
}

// ---- 계산 ----

void ResidencyPlanner::CopyChangedRows() noexcept {
    for (usize index = changedTextures_.Find(true); index != BitArray::NotFound;
         index = changedTextures_.Find(true, index + 1)) {
        changedTextures_[index] = false;
        const TextureRow* row = textures_.FindAt(index);
        if (row == nullptr) {
            continue;
        }

        PlannedTexture& planned = plannedTextures_[index];
        planned.desc = row->desc;
        planned.residentMips = row->residentMips;
        planned.requestedMips = row->requestedMips;
        planned.failedMips = row->failedMips;
        planned.failedOutMips = row->failedOutMips;
        planned.memoryLimit = row->memoryLimit;
        planned.generation = textures_.HandleAt(index).generation;
        planned.alive = true;
    }

    for (usize index = changedUses_.Find(true); index != BitArray::NotFound;
         index = changedUses_.Find(true, index + 1)) {
        changedUses_[index] = false;
        const UseRow* row = uses_.FindAt(index);
        if (row == nullptr) {
            continue;
        }

        PlannedUse& planned = plannedUses_[index];
        planned.desc = row->desc;
        planned.texture = row->texture;
        planned.generation = uses_.HandleAt(index).generation;
        planned.alive = true;
    }
}

Result<void> ResidencyPlanner::Begin(const ResidencyInput& input) noexcept {
    usize planeCount = 0;
    for (const StreamingViewpoint& viewpoint : input.viewpoints) {
        if (!IsViewpointValid(viewpoint)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        planeCount += viewpoint.frustum.planeCount;
    }

    for (const ResidencyPin& pin : input.pins) {
        if (pin.mips == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 마지막 조각이 실패하지 않도록 쓸 메모리를 모두 먼저 확보한다.
    const usize count = textures_.Size();
    if (auto reserved = viewpoints_.TryReserve(input.viewpoints.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = frustumPlanes_.TryReserve(planeCount); !reserved) {
        return reserved;
    }

    if (auto reserved = order_.TryReserve(count); !reserved) {
        return reserved;
    }

    const usize pinCount = input.pins.Size();
    if (auto reserved = pins_.TryReserve(pinCount); !reserved) {
        return reserved;
    }

    if (auto reserved = pinResults_.TryReserve(pinCount); !reserved) {
        return reserved;
    }

    if (auto reserved = pinOrder_.TryReserve(pinCount); !reserved) {
        return reserved;
    }

    if (auto reserved = streamOuts_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = streamIns_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = cancellations_.TryReserve(count); !reserved) {
        return reserved;
    }

    // 용량을 앞에서 잡았으므로 담은 평면의 자리는 옮겨지지 않는다.
    viewpoints_.Clear();
    frustumPlanes_.Clear();
    for (const StreamingViewpoint& viewpoint : input.viewpoints) {
        const Span<const Plane<double>> planes = viewpoint.frustum.Planes();
        const usize first = frustumPlanes_.Size();
        (void)frustumPlanes_.TryAppend(planes);
        (void)viewpoints_.TryPushBack(
            PlanViewpoint(viewpoint, frustumPlanes_.View().Slice(first, planes.Size()), settings_));
    }

    pins_.Clear();
    pinResults_.Clear();
    pinOrder_.Clear();
    (void)pins_.TryAppend(input.pins);
    for (usize index = 0; index < pinCount; ++index) {
        (void)pinResults_.TryPushBack(ResidencyPinResult{});
        (void)pinOrder_.TryPushBack(static_cast<uint32>(index));
    }

    streamOuts_.Clear();
    streamIns_.Clear();
    cancellations_.Clear();

    CopyChangedRows();
    cycleSettings_ = settings_;
    cycleTextures_ = plannedTextures_.Size();
    cycleUses_ = plannedUses_.Size();
    gatheredUses_ = 0;
    ++cycle_;
    for (PlannedTexture& texture : plannedTextures_) {
        ClearDemand(texture);
        texture.usesStale = false;
        texture.listed = false;
    }

    nonStreamingBytes_ = input.nonStreamingBytes;
    fixedBytes_ = input.fixedBytes;
    deviceBytes_ = input.deviceBytes;
    shareLimitBytes_ = input.shareLimitBytes;
    elapsedFrames_ = input.elapsedFrames;
    expiringUses_ = 0;
    nextStep_ = 0;
    running_ = true;
    return Result<void>::Success();
}

Result<bool> ResidencyPlanner::Advance(WorkerScheduler* scheduler) noexcept {
    if (!running_) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    const uint32 steps = cycleSettings_.framesPerUpdate;
    // 곱이 넘치지 않도록 몫과 나머지로 나눈다. 앞의 조각들이 나머지를 하나씩 더 맡는다.
    const usize share = cycleUses_ / steps;
    const usize remainder = cycleUses_ % steps;
    const usize begin = share * nextStep_ + math::Min<usize>(remainder, nextStep_);
    const usize end = begin + share + (nextStep_ < remainder ? 1 : 0);
    if (scheduler != nullptr && end - begin > UsesPerBatch) {
        // 본문은 실패하지 않고, helper를 만들지 못하면 부른 스레드가 모두 계산한다.
        (void)ParallelFor(
            *scheduler, uses_.GetAllocator(), end - begin,
            [this, begin](usize first, usize last) noexcept {
                MeasureUses(begin + first, begin + last);
            },
            ParallelForOptions{.minBatchSize = UsesPerBatch});
    } else {
        MeasureUses(begin, end);
    }

    GatherUses(begin, end);
    ++nextStep_;
    if (nextStep_ < steps) {
        return Result<bool>::Success(false);
    }

    running_ = false;
    PlanTextures();
    UpdateEffectiveBudget();
    ApprovePins();
    DistributeBudget();
    BuildRequests();
    return Result<bool>::Success(true);
}

void ResidencyPlanner::MeasureUses(usize begin, usize end) noexcept {
    for (usize index = begin; index < end; ++index) {
        const PlannedUse& use = plannedUses_[index];
        UseDemand& demand = demands_[index];
        demand.texture = UseDemand::NoTexture;
        if (!use.alive) {
            continue;
        }

        // 텍스처가 사라졌거나 같은 자리에 다른 텍스처가 들어왔으면 이 기록은 효과가 없다.
        const PlannedTexture& texture = plannedTextures_[use.texture.slot.index];
        if (!texture.alive || texture.generation != use.texture.slot.generation) {
            continue;
        }

        // 자리를 다시 쓴 기록은 앞 기록의 값을 물려받지 않는다. 종류가 바뀌면 크기의 뜻이 다르다.
        if (demand.generation != use.generation) {
            demand = UseDemand{};
            demand.generation = use.generation;
        }

        if (demand.kind != use.desc.kind) {
            demand.kind = use.desc.kind;
            demand.measured = false;
        }

        detail::MeasureUse(use.desc, viewpoints_.View(), elapsedFrames_,
                           cycleSettings_.visibleFrames, demand);
        demand.texture = use.texture.slot.index;
    }
}

void ResidencyPlanner::AddDemand(PlannedTexture& texture, const UseDemand& demand) const noexcept {
    ++texture.useCount;
    texture.unseenFrames = math::Min(texture.unseenFrames, demand.unseenFrames);
    if (demand.kind == StreamingUseKind::Unsized) {
        texture.unsizedUnseenFrames = math::Min(texture.unsizedUnseenFrames, demand.unseenFrames);
        texture.hasUnmeasuredUnsizedUse = texture.hasUnmeasuredUnsizedUse || !demand.measured;
        return;
    }

    const bool visible = demand.unseenFrames <= cycleSettings_.visibleFrames;
    texture.hasSizedUse = true;
    if (demand.kind == StreamingUseKind::FullMips) {
        texture.needsAllMips = true;
        texture.showsAllMips = texture.showsAllMips || visible;
        return;
    }

    texture.loadsFully = texture.loadsFully || demand.loadsFully;
    if (!demand.measured) {
        texture.hasUnmeasuredUse = true;
        return;
    }

    if (demand.kind == StreamingUseKind::FixedSize) {
        texture.fixedSize = math::Max(texture.fixedSize, demand.visibleSize);
        return;
    }

    texture.hiddenSize = math::Max(texture.hiddenSize, demand.hiddenSize);
    if (visible) {
        texture.visibleSize = math::Max(texture.visibleSize, demand.visibleSize);
    }
}

void ResidencyPlanner::GatherUses(usize begin, usize end) noexcept {
    for (usize index = begin; index < end; ++index) {
        const UseDemand& demand = demands_[index];
        if (demand.texture != UseDemand::NoTexture) {
            AddDemand(plannedTextures_[demand.texture], demand);
            expiringUses_ += demand.expiring ? 1u : 0u;
        }
    }

    gatheredUses_ = end;
}

void ResidencyPlanner::GatherAgain(usize textureIndex) noexcept {
    PlannedTexture& texture = plannedTextures_[textureIndex];
    ClearDemand(texture);
    const TextureRow* row = textures_.FindAt(textureIndex);
    for (uint32 use = row != nullptr ? row->firstUse : NoUse; use != NoUse;
         use = uses_.FindAt(use)->nextUse) {
        // 계산 도중에 더한 기록은 사본이 없다.
        if (plannedUses_[use].alive) {
            AddDemand(texture, demands_[use]);
        }
    }
}

void ResidencyPlanner::PlanTextures() noexcept {
    stats_ = ResidencyStats{};
    for (usize index = 0; index < cycleTextures_; ++index) {
        PlannedTexture& texture = plannedTextures_[index];
        if (!texture.alive) {
            continue;
        }

        if (texture.usesStale) {
            GatherAgain(index);
        }

        PlanTexture(texture);
        texture.resultGeneration = texture.generation;
        ++stats_.textureCount;
        stats_.useCount += texture.useCount;
        stats_.requiredBytes += texture.desc.BytesFor(texture.result.idealMips);
        stats_.residentBytes += texture.desc.BytesFor(texture.residentMips);
    }

    stats_.expiringUses = expiringUses_;
}

// ---- 결과 ----

Result<TextureResidency>
ResidencyPlanner::FindResidency(StreamingTextureHandle texture) const noexcept {
    if (!textures_.IsValid(texture.slot)) {
        return Result<TextureResidency>::Failure(ErrorCode::StaleHandle);
    }

    const PlannedTexture& planned = plannedTextures_[texture.slot.index];
    if (planned.resultGeneration != texture.slot.generation) {
        return Result<TextureResidency>::Failure(ErrorCode::NotFound);
    }

    return Result<TextureResidency>::Success(planned.result);
}

} // namespace rocks::streaming
