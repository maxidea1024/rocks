#include <Renderer/RenderLocalFogVolumeTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

// 장면 지역 안개 볼륨 표다(Docs/Design/Renderer 40.5e절 LFV1). 규칙은 공개 헤더 주석을 따른다.
namespace rocks::render {

namespace {

// 값 범위(UE LocalFogVolumeComponent.h ClampMin·ClampMax)다.
constexpr float LocalFogVolumeMinFalloff = 1.0f;
constexpr float LocalFogVolumeMaxPhaseG = 0.999f;

} // namespace

RenderLocalFogVolumeTable::RenderLocalFogVolumeTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator) {
}

const char* RenderLocalFogVolumeTable::ValidateDesc(const RenderLocalFogVolumeDesc& desc) noexcept {
    const double doubles[] = {desc.location.x, desc.location.y, desc.location.z, desc.rotation.x,
                              desc.rotation.y, desc.rotation.z, desc.rotation.w, desc.radius};
    bool finite = true;
    for (const double value : doubles) {
        finite = finite && math::IsFinite(value);
    }

    const float floats[] = {
        desc.radialFogExtinction, desc.heightFogExtinction, desc.heightFogFalloff,
        desc.heightFogOffset,     desc.fogPhaseG,           desc.fogAlbedo.x,
        desc.fogAlbedo.y,         desc.fogAlbedo.z,         desc.fogEmissive.x,
        desc.fogEmissive.y,       desc.fogEmissive.z,       desc.fogStartDistance};
    for (const float value : floats) {
        finite = finite && math::IsFinite(value);
    }

    if (!finite) {
        return "local fog volume values are not finite";
    }

    if (!(desc.radius > 0.0)) {
        return "local fog volume radius is not positive";
    }

    if (desc.radialFogExtinction < 0.0f || desc.heightFogExtinction < 0.0f ||
        desc.fogStartDistance < 0.0f || desc.heightFogFalloff < LocalFogVolumeMinFalloff ||
        desc.fogPhaseG < 0.0f || desc.fogPhaseG > LocalFogVolumeMaxPhaseG) {
        return "local fog volume extinction, falloff, phase or start distance is out of range";
    }

    if (desc.fogSortPriority < -LocalFogVolumeMaxSortPriority ||
        desc.fogSortPriority > LocalFogVolumeMaxSortPriority) {
        return "local fog volume sort priority is outside [-127, 127]";
    }

    return nullptr;
}

Result<void> RenderLocalFogVolumeTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderLocalFogVolumeAdd& add : changes.localFogVolumeAdds) {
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

bool RenderLocalFogVolumeTable::IsLive(RenderLocalFogVolumeId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

const RenderLocalFogVolumeDesc*
RenderLocalFogVolumeTable::Find(RenderLocalFogVolumeId id) const noexcept {
    return IsLive(id) ? &descs_[id.slot.index] : nullptr;
}

void RenderLocalFogVolumeTable::Violation(const char* command, RenderLocalFogVolumeId id,
                                          const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render local fog volume {Command} ignored for volume {Index}:{Generation}: "
               "{Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void RenderLocalFogVolumeTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderLocalFogVolumeId id : changes.localFogVolumeRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "local fog volume id is not live");
            continue;
        }

        alive_[id.slot.index] = false;
        --liveCount_;
    }

    for (const RenderLocalFogVolumeAdd& add : changes.localFogVolumeAdds) {
        const uint32 row = add.id.slot.index;
        if (add.id.IsNull() || row >= alive_.Size()) {
            Violation("add", add.id, "null id or index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "local fog volume index is already live");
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

    for (const RenderLocalFogVolumeUpdate& update : changes.localFogVolumeUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "local fog volume id is not live");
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
