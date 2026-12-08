#include <Renderer/ReflectionCaptureTable.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

ReflectionCaptureTable::ReflectionCaptureTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator), orders_(allocator),
      versions_(allocator), capturedVersions_(allocator), slots_(allocator), slotUsed_(allocator) {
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

    if (auto reserved = capturedVersions_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = slots_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    const usize oldRows = slots_.Size();
    (void)capturedVersions_.TryResize(rows);
    (void)slots_.TryResize(rows);
    for (usize row = oldRows; row < rows; ++row) {
        slots_[row] = ReflectionCaptureNoSlot;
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
        capturedVersions_[id.slot.index] = 0;
        ReleaseSlot(id.slot.index);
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

        if (add.desc.source == RenderReflectionCaptureSource::SpecifiedCubemap &&
            !specifiedReported_) {
            specifiedReported_ = true;
            Log::Info(LogRenderer, "Specified-cubemap reflection captures are not rendered yet "
                                   "(RS7b5c); they do not contribute to reflections");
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

void ReflectionCaptureTable::MarkNotCaptured(uint32 row) noexcept {
    if (IsRowAlive(row)) {
        capturedVersions_[row] = 0;
    }
}

void ReflectionCaptureTable::ReleaseSlot(uint32 row) noexcept {
    const uint32 slot = slots_[row];
    if (slot != ReflectionCaptureNoSlot) {
        slotUsed_[slot] = false;
        slots_[row] = ReflectionCaptureNoSlot;
    }
}

Result<uint32> ReflectionCaptureTable::AcquireSlot() noexcept {
    for (uint32 slot = 0; slot < slotUsed_.Size(); ++slot) {
        if (!slotUsed_[slot]) {
            slotUsed_[slot] = true;
            return Result<uint32>::Success(slot);
        }
    }

    if (auto pushed = slotUsed_.TryPushBack(true); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(slotUsed_.Size() - 1));
}

Result<void> ReflectionCaptureTable::PlanCaptures(bool skyLightPresent, double skyDistanceThreshold,
                                                  uint32 limit, uint32 capturesPerFrame,
                                                  bool allowCapture,
                                                  ReflectionCapturePlan& out) noexcept {
    out.captures.Clear();
    out.shadingRows.Clear();
    out.slotCount = 0;
    out.recaptureAll = false;
    auto sorted = BuildSortedRows(limit, out.shadingRows);
    if (!sorted) {
        return Result<void>::Failure(sorted.Error());
    }

    out.dropped = sorted.Value();
    // 용량을 먼저 확보한다(아래는 표 상태를 바꾸므로 중간 실패가 없어야 한다).
    if (auto reserved = out.captures.TryEnsureCapacity(out.shadingRows.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = slotUsed_.TryEnsureCapacity(alive_.Size()); !reserved) {
        return reserved;
    }

    const bool skyChanged = !skyKnown_ || skyPresent_ != skyLightPresent ||
                            (skyLightPresent && skyThreshold_ != skyDistanceThreshold);
    if (skyChanged && skyKnown_) {
        // 내용 판을 올려 모두 대기로 넣는다(다시 찍을 때까지 옛 cube로 셰이딩한다).
        out.recaptureAll = true;
        for (uint32 row = 0; row < alive_.Size(); ++row) {
            if (alive_[row]) {
                versions_[row] = ++nextVersion_;
            }
        }
    }

    skyKnown_ = true;
    skyPresent_ = skyLightPresent;
    skyThreshold_ = skyDistanceThreshold;
    // 한도 밖으로 밀린 행은 slot을 놓는다(다시 들어오면 다시 찍는다).
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (!alive_[row] || slots_[row] == ReflectionCaptureNoSlot) {
            continue;
        }

        bool kept = false;
        for (const uint32 shading : out.shadingRows) {
            kept = kept || shading == row;
        }

        if (!kept) {
            ReleaseSlot(row);
            capturedVersions_[row] = 0;
        }
    }

    // 대기(찍은 판 ≠ 내용 판)를 내용 판 오름차순으로 고른다(찍기를 미루면 고르지 않는다).
    for (const uint32 row : out.shadingRows) {
        if (allowCapture && capturedVersions_[row] != versions_[row]) {
            (void)out.captures.TryPushBack(ReflectionCaptureJob{row, ReflectionCaptureNoSlot});
        }
    }

    algo::Sort(out.captures.View(), [this](const ReflectionCaptureJob& left,
                                           const ReflectionCaptureJob& right) noexcept {
        return versions_[left.row] != versions_[right.row]
                   ? versions_[left.row] < versions_[right.row]
                   : left.row < right.row;
    });
    if (capturesPerFrame != 0 && out.captures.Size() > capturesPerFrame) {
        (void)out.captures.TryResize(capturesPerFrame);
    }

    for (ReflectionCaptureJob& job : out.captures) {
        if (slots_[job.row] == ReflectionCaptureNoSlot) {
            // 용량을 확보했으므로 실패하지 않는다.
            auto slot = AcquireSlot();
            slots_[job.row] = slot ? slot.Value() : ReflectionCaptureNoSlot;
        }

        job.slot = slots_[job.row];
        capturedVersions_[job.row] = versions_[job.row];
    }

    // 셰이딩은 찍힌 행만이다(정렬 순서 유지).
    usize kept = 0;
    for (usize index = 0; index < out.shadingRows.Size(); ++index) {
        const uint32 row = out.shadingRows[index];
        if (capturedVersions_[row] != 0 && slots_[row] != ReflectionCaptureNoSlot) {
            out.shadingRows[kept++] = row;
            out.slotCount = slots_[row] + 1 > out.slotCount ? slots_[row] + 1 : out.slotCount;
        }
    }

    (void)out.shadingRows.TryResize(kept);
    return Result<void>::Success();
}

Result<uint32> ReflectionCaptureTable::BuildSortedRows(uint32 limit,
                                                       Array<uint32>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryEnsureCapacity(liveCount_); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 지정 cube capture는 찍지도 셰이딩하지도 않는다(30.3절 — 복사 경로는 RS7b5c, null cube는
    // 기여 없음).
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row] && descs_[row].source != RenderReflectionCaptureSource::SpecifiedCubemap) {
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
