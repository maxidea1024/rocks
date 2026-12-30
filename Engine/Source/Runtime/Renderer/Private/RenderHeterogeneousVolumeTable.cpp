#include <Renderer/RenderHeterogeneousVolumeTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

// 장면 이종 볼륨 표다(Docs/Design/Renderer 47.5a절 HV1). 규칙은 공개 헤더 주석을 따른다.
namespace rocks::render {

namespace {

bool FiniteMatrix(const Mat4d& matrix) noexcept {
    for (const double value : matrix.m) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

} // namespace

RenderHeterogeneousVolumeTable::RenderHeterogeneousVolumeTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator) {
}

const char*
RenderHeterogeneousVolumeTable::ValidateDesc(const RenderHeterogeneousVolumeDesc& desc) noexcept {
    bool finite = FiniteMatrix(desc.localToWorld) && FiniteMatrix(desc.instanceToLocal);
    const float floats[] = {desc.localBoundsOrigin.x,
                            desc.localBoundsOrigin.y,
                            desc.localBoundsOrigin.z,
                            desc.localBoundsExtent.x,
                            desc.localBoundsExtent.y,
                            desc.localBoundsExtent.z,
                            desc.minimumVoxelSize,
                            desc.stepFactor,
                            desc.shadowStepFactor,
                            desc.shadowBiasFactor,
                            desc.lightingDownsampleFactor,
                            desc.mipBias};
    for (const float value : floats) {
        finite = finite && math::IsFinite(value);
    }

    if (!finite) {
        return "heterogeneous volume transforms or values are not finite";
    }

    if (desc.voxelResolution.x < 1 || desc.voxelResolution.y < 1 || desc.voxelResolution.z < 1) {
        return "heterogeneous volume voxel resolution is below 1";
    }

    if (!(desc.localBoundsExtent.x > 0.0f) || !(desc.localBoundsExtent.y > 0.0f) ||
        !(desc.localBoundsExtent.z > 0.0f) || !(desc.minimumVoxelSize > 0.0f)) {
        return "heterogeneous volume bounds extent or minimum voxel size is not positive";
    }

    if (!(desc.stepFactor > 0.0f) || !(desc.shadowStepFactor > 0.0f) ||
        !(desc.shadowBiasFactor > 0.0f) || !(desc.lightingDownsampleFactor > 0.0f)) {
        return "heterogeneous volume step, shadow or lighting downsample factor is not positive";
    }

    return nullptr;
}

Result<void> RenderHeterogeneousVolumeTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderHeterogeneousVolumeAdd& add : changes.heterogeneousVolumeAdds) {
        const uint32 index = add.id.slot.index;
        if (!add.id.IsNull() && index < RenderIdIndexLimit && index + usize{1} > rows) {
            rows = index + usize{1};
        }
    }

    if (rows == alive_.Size()) {
        return Result<void>::Success();
    }

    // 모든 열의 용량을 확보한 뒤 크기를 바꾼다(부분 실패로 열 크기가 어긋나지 않는다).
    if (auto reserved = generations_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = descs_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    (void)generations_.TryResize(rows);
    (void)alive_.TryResize(rows);
    (void)descs_.TryResize(rows);
    return Result<void>::Success();
}

bool RenderHeterogeneousVolumeTable::IsLive(RenderHeterogeneousVolumeId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

const RenderHeterogeneousVolumeDesc*
RenderHeterogeneousVolumeTable::Find(RenderHeterogeneousVolumeId id) const noexcept {
    return IsLive(id) ? &descs_[id.slot.index] : nullptr;
}

void RenderHeterogeneousVolumeTable::Violation(const char* command,
                                               RenderHeterogeneousVolumeId id,
                                               const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render heterogeneous volume {Command} ignored for volume {Index}:{Generation}: "
               "{Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void RenderHeterogeneousVolumeTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderHeterogeneousVolumeId id : changes.heterogeneousVolumeRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "heterogeneous volume id is not live");
            continue;
        }

        alive_[id.slot.index] = false;
        --liveCount_;
    }

    for (const RenderHeterogeneousVolumeAdd& add : changes.heterogeneousVolumeAdds) {
        const uint32 row = add.id.slot.index;
        if (add.id.IsNull() || row >= alive_.Size()) {
            Violation("add", add.id, "null id or index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "heterogeneous volume index is already live");
            continue;
        }

        if (add.id.slot.generation <= generations_[row]) {
            Violation("add", add.id, "generation is not newer than the removed volume");
            continue;
        }

        if (const char* reason = ValidateDesc(add.desc)) {
            Violation("add", add.id, reason);
            continue;
        }

        generations_[row] = add.id.slot.generation;
        alive_[row] = true;
        descs_[row] = add.desc;
        ++liveCount_;
    }

    for (const RenderHeterogeneousVolumeUpdate& update : changes.heterogeneousVolumeUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "heterogeneous volume id is not live");
            continue;
        }

        if (const char* reason = ValidateDesc(update.desc)) {
            Violation("update", update.id, reason);
            continue;
        }

        descs_[update.id.slot.index] = update.desc;
    }
}

} // namespace rocks::render
