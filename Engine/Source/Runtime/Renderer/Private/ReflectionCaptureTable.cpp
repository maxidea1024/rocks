#include <Renderer/ReflectionCaptureTable.h>

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// 옛 내용으로 셰이딩하면서 다시 찍기를 기다리는 행의 찍은 판이다(어떤 내용 판과도 같지 않다).
constexpr uint64 StaleCaptureVersion = NumericLimits<uint64>::Max();

// 찍은 그림이 같은가다(밝기·반경·상자는 셰이딩 값이라 보지 않는다 — 53.9절).
bool SameCaptureContent(const RenderReflectionCaptureDesc& left,
                        const RenderReflectionCaptureDesc& right) noexcept {
    if (left.source != right.source ||
        left.position + left.captureOffset != right.position + right.captureOffset) {
        return false;
    }

    if (left.source == RenderReflectionCaptureSource::SpecifiedCubemap) {
        return left.cubemap == right.cubemap && left.cubemapMips == right.cubemapMips &&
               left.cubemapContentRevision == right.cubemapContentRevision &&
               left.sourceCubemapAngle == right.sourceCubemapAngle;
    }

    return left.runtimeCapture == right.runtimeCapture &&
           (!left.runtimeCapture || (left.runtimeSkyLightScale == right.runtimeSkyLightScale &&
                                     left.maxViewDistance == right.maxViewDistance &&
                                     left.finiteFarPlane == right.finiteFarPlane));
}

} // namespace

ReflectionCaptureTable::ReflectionCaptureTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator), orders_(allocator),
      versions_(allocator), capturedVersions_(allocator), slots_(allocator), refreshes_(allocator),
      slotUsed_(allocator) {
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

    const Vec3& skyScale = desc.runtimeSkyLightScale;
    if (!skyScale.IsFinite() || skyScale.x < 0.0f || skyScale.y < 0.0f || skyScale.z < 0.0f) {
        return "reflection capture sky light scale is negative or not finite";
    }

    if (!math::IsFinite(desc.maxViewDistance) || desc.maxViewDistance < 0.0) {
        return "reflection capture max view distance is negative or not finite";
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

    if (auto reserved = refreshes_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    const usize oldRows = slots_.Size();
    (void)refreshes_.TryResize(rows);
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

        ReleaseSlot(id.slot.index);
        alive_[id.slot.index] = false;
        capturedVersions_[id.slot.index] = 0;
        refreshes_[id.slot.index] = Refresh{};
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

        const uint32 row = update.id.slot.index;
        if (!SameCaptureContent(descs_[row], update.desc)) {
            versions_[row] = ++nextVersion_;
        }

        descs_[row] = update.desc;
    }

    ApplyRefreshes(changes);
}

void ReflectionCaptureTable::ApplyRefreshes(const SceneChangeList& changes) noexcept {
    for (const RenderReflectionCaptureRefresh& request : changes.reflectionCaptureRefreshes) {
        if (!IsLive(request.id)) {
            Violation("refresh", request.id, "reflection capture id is not live");
            continue;
        }

        const uint32 row = request.id.slot.index;
        Refresh& refresh = refreshes_[row];
        refresh.requested = true;
        refresh.immediate = refresh.immediate || request.immediate;
        refresh.smooth = refresh.smooth || request.smoothBlend;
        versions_[row] = ++nextVersion_;
    }
}

void ReflectionCaptureTable::MarkNotCaptured(uint32 row) noexcept {
    if (!IsRowAlive(row)) {
        return;
    }

    Refresh& refresh = refreshes_[row];
    if (!refresh.blendStarted) {
        capturedVersions_[row] = 0;
        return;
    }

    // 새 slot의 그림이 모자라다. 옛 slot을 계속 쓰면서 다시 부드럽게 찍는다.
    slotUsed_[slots_[row]] = false;
    slots_[row] = refresh.blendSlot;
    refresh.blendSlot = ReflectionCaptureNoSlot;
    refresh.blend = 1.0f;
    refresh.blendStarted = false;
    refresh.requested = true;
    refresh.smooth = true;
    capturedVersions_[row] = StaleCaptureVersion;
}

ReflectionCaptureSlotUse ReflectionCaptureTable::SlotUse(uint32 row) const noexcept {
    const Refresh& refresh = refreshes_[row];
    ReflectionCaptureSlotUse use;
    use.slot = slots_[row];
    use.fade = refresh.fade;
    use.blendSlot = refresh.blendSlot;
    use.blend = refresh.blend;
    return use;
}

void ReflectionCaptureTable::ReleaseSlot(uint32 row) noexcept {
    const uint32 slot = slots_[row];
    if (slot != ReflectionCaptureNoSlot) {
        slotUsed_[slot] = false;
        slots_[row] = ReflectionCaptureNoSlot;
    }

    Refresh& refresh = refreshes_[row];
    if (refresh.blendSlot != ReflectionCaptureNoSlot) {
        slotUsed_[refresh.blendSlot] = false;
        refresh.blendSlot = ReflectionCaptureNoSlot;
        refresh.blend = 1.0f;
    }
}

uint32 ReflectionCaptureTable::UsedSlots() const noexcept {
    uint32 used = 0;
    for (const bool slot : slotUsed_) {
        used += slot ? 1u : 0u;
    }

    return used;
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

void ReflectionCaptureTable::AdvanceFades(const ReflectionCapturePlanInputs& inputs) noexcept {
    const auto step = [&inputs](float value, float seconds) noexcept {
        if (!inputs.animate || !(seconds > 0.0f)) {
            return 1.0f;
        }

        const float next = value + math::Max(inputs.deltaSeconds, 0.0f) / seconds;
        return next < 1.0f ? next : 1.0f;
    };
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        Refresh& refresh = refreshes_[row];
        refresh.blendStarted = false;
        if (!alive_[row]) {
            continue;
        }

        refresh.fade = refresh.fade < 1.0f ? step(refresh.fade, inputs.fadeInSeconds) : 1.0f;
        if (refresh.blendSlot == ReflectionCaptureNoSlot) {
            continue;
        }

        refresh.blend = step(refresh.blend, inputs.smoothBlendSeconds);
        if (refresh.blend >= 1.0f) {
            slotUsed_[refresh.blendSlot] = false;
            refresh.blendSlot = ReflectionCaptureNoSlot;
        }
    }
}

void ReflectionCaptureTable::ApplySkyChange(const ReflectionCapturePlanInputs& inputs,
                                            ReflectionCapturePlan& out) noexcept {
    const bool skyChanged =
        !skyKnown_ || skyPresent_ != inputs.skyLightPresent ||
        (inputs.skyLightPresent && skyThreshold_ != inputs.skyDistanceThreshold);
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
    skyPresent_ = inputs.skyLightPresent;
    skyThreshold_ = inputs.skyDistanceThreshold;
}

void ReflectionCaptureTable::ReleaseUnshadedSlots(const ReflectionCapturePlan& out) noexcept {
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
            refreshes_[row].shown = false;
        }
    }
}

bool ReflectionCaptureTable::CapturesBefore(const ReflectionCapturePlanInputs& inputs, uint32 left,
                                            uint32 right) const noexcept {
    // 첫 적재분은 모두 찍으므로 바뀐 순서면 된다.
    if (firstCapturesDone_) {
        const Refresh& a = refreshes_[left];
        const Refresh& b = refreshes_[right];
        if (a.immediate != b.immediate) {
            return a.immediate;
        }

        if (a.requested != b.requested) {
            return a.requested;
        }

        if (inputs.hasViewOrigin) {
            const double leftDistance = (descs_[left].position - inputs.viewOrigin).LengthSquared();
            const double rightDistance =
                (descs_[right].position - inputs.viewOrigin).LengthSquared();
            if (leftDistance != rightDistance) {
                return leftDistance < rightDistance;
            }
        }
    }

    return versions_[left] != versions_[right] ? versions_[left] < versions_[right] : left < right;
}

void ReflectionCaptureTable::SelectCaptures(const ReflectionCapturePlanInputs& inputs,
                                            ReflectionCapturePlan& out) noexcept {
    // 앞 계획에서 찍은 것이 모자랐으면 GPU 쪽이 이미 MarkNotCaptured를 불렀다. 남은 것은 보였다.
    for (const uint32 row : out.shadingRows) {
        refreshes_[row].shown = refreshes_[row].shown || capturedVersions_[row] != 0;
    }

    // 찍기를 미루면 고르지 않는다. 요청은 남는다.
    if (!inputs.allowCapture) {
        for (const uint32 row : out.shadingRows) {
            out.waitingForScene += capturedVersions_[row] != versions_[row] ? 1u : 0u;
        }

        return;
    }

    // 대기는 찍은 판 ≠ 내용 판이다. 섞는 중인 행의 부드러운 요청은 섞기가 끝나야 든다.
    bool blending = false;
    for (const uint32 row : out.shadingRows) {
        if (capturedVersions_[row] == versions_[row]) {
            continue;
        }

        if (refreshes_[row].smooth && refreshes_[row].blendSlot != ReflectionCaptureNoSlot) {
            blending = true;
            continue;
        }

        if (inputs.texturesSettling && !refreshes_[row].shown &&
            descs_[row].source != RenderReflectionCaptureSource::SpecifiedCubemap) {
            ++out.waitingForTextures;
            continue;
        }

        (void)out.captures.TryPushBack(ReflectionCaptureJob{row, ReflectionCaptureNoSlot});
    }

    algo::Sort(out.captures.View(), [this, &inputs](const ReflectionCaptureJob& left,
                                                    const ReflectionCaptureJob& right) noexcept {
        return CapturesBefore(inputs, left.row, right.row);
    });
    // capture가 있는데 대기가 비면 첫 적재가 끝난 것이다.
    const bool idle = out.captures.IsEmpty() && !blending;
    const bool waits = out.waitingForTextures != 0;
    out.textureWaitStarted = waits && !waitedForTextures_;
    waitedForTextures_ = waits;
    if (idle && !waits && !out.shadingRows.IsEmpty()) {
        firstCapturesDone_ = true;
    }

    if (firstCapturesDone_ && inputs.capturesPerFrame != 0) {
        usize immediate = 0;
        while (immediate < out.captures.Size() &&
               refreshes_[out.captures[immediate].row].immediate) {
            ++immediate;
        }

        const usize budget = immediate + inputs.capturesPerFrame;
        if (out.captures.Size() > budget) {
            capturesLeft_ = static_cast<uint32>(out.captures.Size() - budget);
            (void)out.captures.TryResize(budget);
        }
    }

    if (!idle || !firstCapturesDone_ || !inputs.continuous || !inputs.animate) {
        return;
    }

    // 계속 찍기: 가장 오래전에 찍은 것부터 예산만큼(0이어도 하나)이다. 처음 찍기를 텍스처 때문에
    // 미룬 것은 뺀다.
    for (const uint32 row : out.shadingRows) {
        if (descs_[row].runtimeCapture && capturedVersions_[row] != 0) {
            (void)out.captures.TryPushBack(ReflectionCaptureJob{row, ReflectionCaptureNoSlot});
        }
    }

    algo::Sort(out.captures.View(), [this](const ReflectionCaptureJob& left,
                                           const ReflectionCaptureJob& right) noexcept {
        return refreshes_[left.row].captureOrder < refreshes_[right.row].captureOrder;
    });
    const usize wanted = inputs.capturesPerFrame != 0 ? inputs.capturesPerFrame : 1u;
    if (out.captures.Size() > wanted) {
        (void)out.captures.TryResize(wanted);
    }
}

void ReflectionCaptureTable::StartCapture(const ReflectionCapturePlanInputs& inputs,
                                          ReflectionCaptureJob& job) noexcept {
    const uint32 row = job.row;
    Refresh& refresh = refreshes_[row];
    const bool captured = capturedVersions_[row] != 0 && slots_[row] != ReflectionCaptureNoSlot;
    const bool blends = captured && refresh.smooth && inputs.animate &&
                        inputs.smoothBlendSeconds > 0.0f && UsedSlots() < inputs.limit;
    if (blends) {
        refresh.blendSlot = slots_[row];
        refresh.blend = 0.0f;
        refresh.blendStarted = true;
        slots_[row] = ReflectionCaptureNoSlot;
    }

    if (slots_[row] == ReflectionCaptureNoSlot) {
        // 용량을 확보했으므로 실패하지 않는다.
        auto slot = AcquireSlot();
        slots_[row] = slot ? slot.Value() : ReflectionCaptureNoSlot;
    }

    if (!captured) {
        // 첫 적재분과 immediate는 바로 보인다.
        const bool fades = firstCapturesDone_ && !refresh.immediate && inputs.animate &&
                           inputs.fadeInSeconds > 0.0f;
        refresh.fade = fades ? 0.0f : 1.0f;
    }

    refresh.requested = false;
    refresh.immediate = false;
    refresh.smooth = false;
    refresh.captureOrder = ++nextCapture_;
    capturedVersions_[row] = versions_[row];
    job.slot = slots_[row];
}

Result<void> ReflectionCaptureTable::PlanCaptures(const ReflectionCapturePlanInputs& inputs,
                                                  ReflectionCapturePlan& out) noexcept {
    out.captures.Clear();
    out.shadingRows.Clear();
    out.slotCount = 0;
    out.recaptureAll = false;
    out.waitingForScene = 0;
    out.waitingForTextures = 0;
    out.textureWaitStarted = false;
    capturesLeft_ = 0;
    auto sorted = BuildSortedRows(inputs.limit, out.shadingRows);
    if (!sorted) {
        return Result<void>::Failure(sorted.Error());
    }

    out.dropped = sorted.Value();
    // 용량을 먼저 확보한다(아래는 표 상태를 바꾸므로 중간 실패가 없어야 한다).
    if (auto reserved = out.captures.TryEnsureCapacity(out.shadingRows.Size()); !reserved) {
        return reserved;
    }

    // 섞는 동안 행 하나가 slot 둘을 쓴다.
    if (auto reserved = slotUsed_.TryEnsureCapacity(alive_.Size() * 2); !reserved) {
        return reserved;
    }

    AdvanceFades(inputs);
    ApplySkyChange(inputs, out);
    ReleaseUnshadedSlots(out);
    SelectCaptures(inputs, out);
    for (ReflectionCaptureJob& job : out.captures) {
        StartCapture(inputs, job);
    }

    // 셰이딩은 찍힌 행만이다(정렬 순서 유지).
    usize kept = 0;
    for (usize index = 0; index < out.shadingRows.Size(); ++index) {
        const uint32 row = out.shadingRows[index];
        if (capturedVersions_[row] == 0 || slots_[row] == ReflectionCaptureNoSlot) {
            continue;
        }

        out.shadingRows[kept++] = row;
        out.slotCount = math::Max(out.slotCount, slots_[row] + 1);
        const uint32 blendSlot = refreshes_[row].blendSlot;
        if (blendSlot != ReflectionCaptureNoSlot) {
            out.slotCount = math::Max(out.slotCount, blendSlot + 1);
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

    // 지정 cube capture는 cube가 있을 때만 찍고 셰이딩한다(30.3절 RS7b5c — null cube는 게임 lane이
    // 쓸 수 없다고 알린 것이라 기여하지 않는다).
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        const bool contributes =
            descs_[row].source != RenderReflectionCaptureSource::SpecifiedCubemap ||
            !descs_[row].cubemap.IsNull();
        if (alive_[row] && contributes) {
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
