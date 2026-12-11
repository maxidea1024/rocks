#include <Renderer/RenderDecalTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

RenderDecalTable::RenderDecalTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator) {
}

const char* RenderDecalTable::ValidateDesc(const RenderDecalDesc& desc) noexcept {
    bool finiteMatrix = true;
    for (int row = 0; row < 4; ++row) {
        const Vector4<double> values = desc.decalToWorld.Row(row);
        finiteMatrix = finiteMatrix && math::IsFinite(values.x) && math::IsFinite(values.y) &&
                       math::IsFinite(values.z) && math::IsFinite(values.w);
    }

    const double times[] = {desc.spawnTime, desc.fadeStartDelay, desc.fadeDuration,
                            desc.fadeInStartDelay, desc.fadeInDuration};
    bool finiteTimes = math::IsFinite(desc.fadeScreenSize);
    for (const double value : times) {
        finiteTimes = finiteTimes && math::IsFinite(value);
    }

    const bool finiteColor = math::IsFinite(desc.decalColor.x) &&
                             math::IsFinite(desc.decalColor.y) &&
                             math::IsFinite(desc.decalColor.z) && math::IsFinite(desc.decalColor.w);
    if (!finiteMatrix || !finiteTimes || !finiteColor) {
        return "decal values are not finite";
    }

    if (desc.fadeScreenSize < 0.0 || desc.fadeStartDelay < 0.0 || desc.fadeDuration < 0.0 ||
        desc.fadeInStartDelay < 0.0 || desc.fadeInDuration < 0.0) {
        return "decal fade screen size or fade times are negative";
    }

    return nullptr;
}

Result<void> RenderDecalTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderDecalAdd& add : changes.decalAdds) {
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

bool RenderDecalTable::IsLive(RenderDecalId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

const RenderDecalDesc* RenderDecalTable::Find(RenderDecalId id) const noexcept {
    return IsLive(id) ? &descs_[id.slot.index] : nullptr;
}

void RenderDecalTable::Violation(const char* command, RenderDecalId id,
                                 const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render decal {Command} ignored for decal {Index}:{Generation}: {Reason}", command,
               id.slot.index, id.slot.generation, reason);
}

void RenderDecalTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderDecalId id : changes.decalRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "decal id is not live");
            continue;
        }

        alive_[id.slot.index] = false;
        --liveCount_;
    }

    for (const RenderDecalAdd& add : changes.decalAdds) {
        const uint32 row = add.id.slot.index;
        if (add.id.IsNull() || row >= alive_.Size()) {
            Violation("add", add.id, "null decal id or index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "decal index is already live");
            continue;
        }

        if (add.id.slot.generation <= generations_[row]) {
            Violation("add", add.id, "generation is not newer than the removed decal");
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

    for (const RenderDecalUpdate& update : changes.decalUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "decal id is not live");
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
