#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainRectChangeStep.h>
#include <TerrainTools/Edit/TerrainChangeSwap.h>
#include <TerrainTools/Edit/TerrainRecordDirection.h>
#include <World/World.h>

namespace rocks {

namespace {

// 사각형의 정점 수다(뒤집혔으면 0).
usize RectChangeVertexCount(const TerrainVertexRect& rect) noexcept {
    if (rect.max.x < rect.min.x || rect.max.y < rect.min.y) {
        return 0;
    }

    const usize width = static_cast<usize>(rect.max.x - rect.min.x) + 1;
    const usize height = static_cast<usize>(rect.max.y - rect.min.y) + 1;
    return width * height;
}

usize RectChangePlaneBytes(const TerrainEditLayerWeights& plane) noexcept {
    return plane.weights.Size() * sizeof(uint8) + plane.alpha.Size() * sizeof(uint16);
}

// layer 항목 사본이 쥔 평면 byte다.
usize RectChangeEntryBytes(const TerrainEditLayerData& data) noexcept {
    usize bytes = (data.heights.Size() + data.heightAlpha.Size()) * sizeof(uint16);
    for (const TerrainEditLayerWeights& plane : data.weights) {
        bytes += RectChangePlaneBytes(plane);
    }

    return bytes;
}

} // namespace

TerrainRectChangeStep::TerrainRectChangeStep(World& world, ObjectHandle owner,
                                             const Guid& terrainGuid) noexcept
    : world_(&world), owner_(owner), terrainGuid_(terrainGuid) {
}

TerrainRectChangeStep::~TerrainRectChangeStep() = default;

Result<void> TerrainRectChangeStep::TryAddChange(const TerrainChangeRecord& change) noexcept {
    if (change.component.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = RectChangeVertexCount(change.localRect);
    const bool narrow = change.plane == TerrainChangePlane::Weights;
    const usize held = narrow ? change.before8.Size() : change.before16.Size();
    if (count == 0 || held != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = records_.TryEnsureCapacity(records_.Size() + 1); !reserved) {
        return reserved;
    }

    Record record;
    record.component = change.component;
    record.rect = change;
    record.rect.before16 = {};
    record.rect.before8 = {};
    record.heldPlaneExists = change.planeExisted;
    if (narrow) {
        if (auto copied = record.held8.TryAppend(change.before8); !copied) {
            return copied;
        }

        record.bytes = count * sizeof(uint8);
    } else {
        if (auto copied = record.held16.TryAppend(change.before16); !copied) {
            return copied;
        }

        record.bytes = count * sizeof(uint16);
    }

    snapshotBytes_ += record.bytes;
    (void)records_.TryPushBack(Move(record)); // 자리를 확보했다
    return Result<void>::Success();
}

Result<void>
TerrainRectChangeStep::TryAddLayerEntry(const TerrainLayerEntryRecord& entry) noexcept {
    if (entry.component.IsNull() ||
        (entry.change == TerrainLayerEntryChange::Removed && entry.removed == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = records_.TryEnsureCapacity(records_.Size() + 1); !reserved) {
        return reserved;
    }

    Record record;
    record.component = entry.component;
    record.kind = RecordKind::LayerEntry;
    record.layerEntry = entry;
    record.layerEntry.removed = nullptr;
    record.layerEntry.added = nullptr;
    if (entry.removed != nullptr) {
        auto cloned = entry.removed->TryClone();
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        record.removedData = Move(cloned.Value());
        record.hasRemoved = true;
        record.bytes += RectChangeEntryBytes(record.removedData);
    }

    if (entry.added != nullptr) {
        auto cloned = entry.added->TryClone();
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        record.addedData = Move(cloned.Value());
        record.hasAdded = true;
        record.bytes += RectChangeEntryBytes(record.addedData);
    }

    snapshotBytes_ += record.bytes;
    (void)records_.TryPushBack(Move(record)); // 자리를 확보했다
    return Result<void>::Success();
}

Result<void>
TerrainRectChangeStep::TryAddWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept {
    const bool isRemoved = plane.replacement.IsNull();
    if (plane.component.IsNull() || plane.layerInfo.IsNull() ||
        (isRemoved && plane.removed == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = records_.TryEnsureCapacity(records_.Size() + 1); !reserved) {
        return reserved;
    }

    Record record;
    record.component = plane.component;
    record.kind = RecordKind::WeightPlane;
    record.weightPlane = plane;
    record.weightPlane.removed = nullptr;
    if (isRemoved) {
        record.removedPlane.layerInfo = plane.layerInfo;
        if (auto copied = record.removedPlane.weights.TryAppend(plane.removed->weights); !copied) {
            return copied;
        }

        if (auto copied = record.removedPlane.alpha.TryAppend(plane.removed->alpha); !copied) {
            return copied;
        }

        record.bytes = RectChangePlaneBytes(record.removedPlane);
    }

    snapshotBytes_ += record.bytes;
    (void)records_.TryPushBack(Move(record)); // 자리를 확보했다
    return Result<void>::Success();
}

Result<void> TerrainRectChangeStep::CheckApply() const noexcept {
    return world_->CheckSettle();
}

Result<void> TerrainRectChangeStep::ApplyRecord(Record& record, bool toRedoSide,
                                                bool& missing) noexcept {
    bool reached = false;
    auto applied = world_->With<TerrainComponent>(
        record.component, [&](TerrainComponent& component) noexcept -> Result<void> {
            reached = true;
            TerrainComponentEditData* data = component.EditData();
            if (data == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (record.kind == RecordKind::Rect) {
                return TerrainSwapChangeRect(*data, record.rect, record.held16.View(),
                                             record.held8.View(), record.heldPlaneExists);
            }

            // 사본 자리는 기록 배열이 옮길 수 있어 적용 때마다 다시 잇는다.
            const TerrainRecordDirection direction =
                toRedoSide ? TerrainRecordDirection::Undo : TerrainRecordDirection::Redo;
            if (record.kind == RecordKind::WeightPlane) {
                TerrainWeightPlaneRecord plane = record.weightPlane;
                plane.removed = plane.replacement.IsNull() ? &record.removedPlane : nullptr;
                return TerrainApplyWeightPlane(*data, plane, direction);
            }

            TerrainLayerEntryRecord entry = record.layerEntry;
            entry.removed = record.hasRemoved ? &record.removedData : nullptr;
            entry.added = record.hasAdded ? &record.addedData : nullptr;
            return TerrainApplyLayerEntry(*data, entry, direction);
        });
    missing = !applied && !reached;
    return applied;
}

void TerrainRectChangeStep::RequestMerge(const Record& record) noexcept {
    TerrainWorldSubsystem* subsystem = world_->GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} change was applied but the World has no terrain index; "
                     "the merged result was not requested",
                     terrainGuid_);
        return;
    }

    Result<void> requested = Result<void>::Success();
    if (record.kind == RecordKind::LayerEntry) {
        requested = subsystem->RequestFullMerge(terrainGuid_, TerrainMergeKind::Heightmap |
                                                                  TerrainMergeKind::Weightmap);
    } else {
        const bool isWeights = record.kind == RecordKind::WeightPlane ||
                               record.rect.plane == TerrainChangePlane::Weights;
        const TerrainMergeKind kind =
            isWeights ? TerrainMergeKind::Weightmap : TerrainMergeKind::Heightmap;
        requested = subsystem->RequestMerge(terrainGuid_, record.component, kind);
    }

    if (!requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} change was applied but its merge could not be requested: "
                     "{Error}",
                     terrainGuid_, ErrorCodeName(requested.Error()));
    }
}

Result<void> TerrainRectChangeStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    ErrorCode first = ErrorCode::None;
    const usize count = records_.Size();
    for (usize step = 0; step < count; ++step) {
        // undo는 뒤 기록부터, redo는 앞 기록부터다.
        Record& record = records_[toRedoSide ? count - 1 - step : step];
        if (record.redoSide == toRedoSide) {
            continue;
        }

        bool missing = false;
        auto applied = ApplyRecord(record, toRedoSide, missing);
        if (applied) {
            record.redoSide = toRedoSide;
            ++changed_;
            RequestMerge(record);
            continue;
        }

        if (missing) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} change record {Index} was skipped: its component "
                         "could not be read ({Error})",
                         terrainGuid_, toRedoSide ? count - 1 - step : step,
                         ErrorCodeName(applied.Error()));
            if (first == ErrorCode::None) {
                first = ErrorCode::NotFound;
            }

            continue;
        }

        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} change record {Index} could not be applied: {Error}",
                   terrainGuid_, toRedoSide ? count - 1 - step : step,
                   ErrorCodeName(applied.Error()));
        return applied;
    }

    if (first != ErrorCode::None) {
        return Result<void>::Failure(first);
    }

    return Result<void>::Success();
}

usize TerrainRectChangeStep::AppendChanged(Array<ObjectHandle>& revived,
                                           Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool TerrainRectChangeStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

void TerrainRectChangeStep::VisitPackageAnchors(
    editor::PackageAnchorVisitor& visitor) const noexcept {
    if (!owner_.IsNull()) {
        visitor.Visit(owner_);
    }
}

Result<bool> TerrainRectChangeStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    // 기준 Actor가 끝났으면 패키지 기준을 잃으므로 아무것도 바꾸지 않고 Destroyed다(StructuralStep
    // 계약 — 기록부가 구간 끝에 비운다).
    if (!owner_.IsNull() && table.IsEnded(owner_)) {
        return Result<bool>::Failure(ErrorCode::Destroyed);
    }

    bool changed = false;
    usize kept = 0;
    for (usize index = 0; index < records_.Size(); ++index) {
        Record& record = records_[index];
        const ObjectHandle mapped = table.Map(record.component);
        changed = changed || mapped != record.component;
        if (mapped.IsNull()) {
            snapshotBytes_ -= record.bytes;
            continue;
        }

        record.component = mapped;
        record.rect.component = mapped;
        record.layerEntry.component = mapped;
        record.weightPlane.component = mapped;
        if (kept != index) {
            records_[kept] = Move(record);
        }

        ++kept;
    }

    (void)records_.TryResize(kept); // 축소는 실패하지 않는다
    const ObjectHandle owner = table.Map(owner_);
    changed = changed || owner != owner_;
    owner_ = owner;
    return Result<bool>::Success(changed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
