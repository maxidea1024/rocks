#include <Renderer/ReflectionCaptureTable.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

ReflectionCaptureTable::ReflectionCaptureTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator), orders_(allocator),
      versions_(allocator) {
}

const char* ReflectionCaptureTable::ValidateDesc(const RenderReflectionCaptureDesc& desc) noexcept {
    if (desc.shape != RenderReflectionCaptureShape::Sphere &&
        desc.shape != RenderReflectionCaptureShape::Box) {
        return "unknown reflection capture shape";
    }

    bool finiteMatrix = true;
    for (int row = 0; row < 4; ++row) {
        const Vector4<double> values = desc.worldToBox.Row(row);
        finiteMatrix = finiteMatrix && math::IsFinite(values.x) && math::IsFinite(values.y) &&
                       math::IsFinite(values.z) && math::IsFinite(values.w);
    }

    if (!desc.position.IsFinite() || !desc.captureOffset.IsFinite() || !desc.boxScales.IsFinite() ||
        !finiteMatrix || !math::IsFinite(desc.influenceRadius) ||
        !math::IsFinite(desc.boxTransitionDistance) || !math::IsFinite(desc.brightness)) {
        return "reflection capture values are not finite";
    }

    if (!(desc.influenceRadius > 0.0)) {
        return "reflection capture influence radius is not positive";
    }

    if (desc.brightness < 0.0 || desc.boxTransitionDistance < 0.0) {
        return "reflection capture brightness or box transition distance is negative";
    }

    return nullptr;
}

Result<void> ReflectionCaptureTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderReflectionCaptureAdd& add : changes.reflectionCaptureAdds) {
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

    if (auto reserved = orders_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = versions_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    (void)generations_.TryResize(rows);
    (void)alive_.TryResize(rows);
    (void)descs_.TryResize(rows);
    (void)orders_.TryResize(rows);
    (void)versions_.TryResize(rows);
    return Result<void>::Success();
}

bool ReflectionCaptureTable::IsLive(RenderReflectionCaptureId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

const RenderReflectionCaptureDesc*
ReflectionCaptureTable::Find(RenderReflectionCaptureId id) const noexcept {
    return IsLive(id) ? &descs_[id.slot.index] : nullptr;
}

void ReflectionCaptureTable::Violation(const char* command, RenderReflectionCaptureId id,
                                       const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render reflection capture {Command} ignored for capture {Index}:{Generation}: "
               "{Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void ReflectionCaptureTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderReflectionCaptureId id : changes.reflectionCaptureRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "reflection capture id is not live");
            continue;
        }

        alive_[id.slot.index] = false;
        --liveCount_;
    }

    for (const RenderReflectionCaptureAdd& add : changes.reflectionCaptureAdds) {
        const uint32 row = add.id.slot.index;
        if (add.id.IsNull() || row >= alive_.Size()) {
            Violation("add", add.id,
                      "null reflection capture id or index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "reflection capture index is already live");
            continue;
        }

        if (add.id.slot.generation <= generations_[row]) {
            Violation("add", add.id, "generation is not newer than the removed capture");
            continue;
        }

        if (const char* reason = ValidateDesc(add.desc)) {
            Violation("add", add.id, reason);
            continue;
        }

        generations_[row] = add.id.slot.generation;
        alive_[row] = true;
        descs_[row] = add.desc;
        orders_[row] = ++nextOrder_;
        versions_[row] = ++nextVersion_;
        ++liveCount_;
    }

    for (const RenderReflectionCaptureUpdate& update : changes.reflectionCaptureUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "reflection capture id is not live");
            continue;
        }

        if (const char* reason = ValidateDesc(update.desc)) {
            Violation("update", update.id, reason);
            continue;
        }

        descs_[update.id.slot.index] = update.desc;
        versions_[update.id.slot.index] = ++nextVersion_;
    }
}

Result<uint32> ReflectionCaptureTable::BuildSortedRows(uint32 limit,
                                                       Array<uint32>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryEnsureCapacity(liveCount_); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row]) {
            (void)out.TryPushBack(row);
        }
    }

    // UE는 등록 순서로 상한까지 담은 뒤 정렬한다(RendererScene.cpp:5092·5191).
    algo::Sort(out.View(), [this](uint32 left, uint32 right) noexcept {
        return orders_[left] < orders_[right];
    });
    uint32 dropped = 0;
    if (out.Size() > limit) {
        dropped = static_cast<uint32>(out.Size() - limit);
        (void)out.TryResize(limit);
    }

    // 영향 반경 오름차순, 같으면 행 번호(UE FReflectionCaptureSortKey — Guid 대신)다.
    algo::Sort(out.View(), [this](uint32 left, uint32 right) noexcept {
        const double a = descs_[left].influenceRadius;
        const double b = descs_[right].influenceRadius;
        return a != b ? a < b : left < right;
    });
    return Result<uint32>::Success(dropped);
}

} // namespace rocks::render
