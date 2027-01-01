// BakeRunner의 볼륨 라이트맵 부분이다(Docs/Design/Ignis 14.18.6·14.18.7절).
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Volume/BakeVolumePoint.h>
#include <IgnisCore/Volume/BakeVolumeSelection.h>

#include "BakeRunner.h"
#include "BakeVolumeFinisher.h"

namespace rocks::ignis {

namespace BakeRunnerVolume_cpp {

// 한 묶음의 최소 단위 수와, 단위 하나를 맡는 스레드 수다. 단위 하나가 약 2 MB다.
constexpr usize MinBatchUnits = 4;
constexpr usize ThreadsPerBatchUnit = 4;
// 스레드가 한 번에 맡는 표본점 수다.
constexpr uint32 PointsPerJob = 4;
static_assert(BakeVolumeBrickPoints % PointsPerJob == 0);
// 진단에 담는 길이의 단위 수(cm마다)다.
constexpr double LengthUnitsPerCentimeter = 1000.0;
constexpr double BytesPerMiB = 1024.0 * 1024.0;

uint64 LengthUnits(double centimeters) noexcept {
    return static_cast<uint64>(centimeters * LengthUnitsPerCentimeter + 0.5);
}

} // namespace BakeRunnerVolume_cpp

ErrorCode BakeRunner::PlanVolume() noexcept {
    auto tree = BuildBakeVolumeTree(scene_, *this, allocator_);
    if (!tree) {
        return tree.Error();
    }

    volume_ = static_cast<BakeVolumeTree&&>(tree.Value());
    if (volume_.bricks.IsEmpty()) {
        return ErrorCode::None;
    }

    if (const ErrorCode error = PrepareBackend(); error != ErrorCode::None) {
        return error;
    }

    if (auto trimmed = TrimBakeVolumeTree(volume_, scene_, *backend_, *this, desc_.cancel);
        !trimmed) {
        return trimmed.Error();
    }

    auto selected = SelectBakeVolumeBricks(volume_, scene_.bakedLevels.View(), allocator_);
    if (!selected) {
        return selected.Error();
    }

    volumeBricks_ = static_cast<Array<uint32>&&>(selected.Value());
    volumeHash_ = HashBakeVolumeTree(volume_, volumeBricks_.View());
    return RecordVolumePlan();
}

ErrorCode BakeRunner::RecordVolumePlan() noexcept {
    using namespace BakeRunnerVolume_cpp;
    if (volume_.growth != BakeVolumeGrowth::None) {
        BakeRunDiagnostic out;
        out.code = IgnisDiagnosticCode::VolumeCellSizeIncreased;
        out.severity = IgnisDiagnosticSeverity::Warning;
        out.detail = static_cast<uint64>(volume_.growth);
        out.values[0] = LengthUnits(scene_.settings.volumeLightmapDetailCellSize);
        out.values[1] = LengthUnits(volume_.grid.cellSize);
        if (!diagnostics_.TryPushBack(out)) {
            return ErrorCode::OutOfMemory;
        }
    }

    if (volume_.droppedBricks > 0) {
        BakeRunDiagnostic out;
        out.code = IgnisDiagnosticCode::VolumeBricksDropped;
        out.severity = IgnisDiagnosticSeverity::Warning;
        out.detail = volume_.droppedBricks;
        out.values[0] = volume_.bricks.Size();
        out.values[1] = static_cast<uint64>(
            double{scene_.settings.volumeLightmapMaximumBrickMemoryMiB} * BytesPerMiB);
        if (!diagnostics_.TryPushBack(out)) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

uint64 BakeRunner::VolumeWorkOf(uint64 points, uint32 samples) const noexcept {
    return points * samples * BakeVolumeHemisphereCount;
}

usize BakeRunner::VolumeBatchUnits() const noexcept {
    using namespace BakeRunnerVolume_cpp;
    return math::Max(MinBatchUnits, static_cast<usize>(threads_) / ThreadsPerBatchUnit);
}

ErrorCode BakeRunner::ComputeVolume(Span<const uint32> units) noexcept {
    const usize batchUnits = VolumeBatchUnits();
    for (usize first = 0; first < units.Size(); first += batchUnits) {
        const usize count = math::Min(batchUnits, units.Size() - first);
        if (const ErrorCode error = ComputeVolumeBatch(units.Slice(first, count));
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = FinishUnits(count); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::ComputeVolumeBatch(Span<const uint32> batch) noexcept {
    Array<Optional<BakeVolumeUnitData>> data(allocator_);
    if (const ErrorCode error = SampleVolumeUnits(batch, volumeSamples_, data);
        error != ErrorCode::None) {
        return error;
    }

    stage_ = BakeWorkerFailure::WriteFailed;
    const ErrorCode written = ForEach(batch.Size(), [&](usize slot) noexcept {
        const ErrorCode error = WriteVolumeUnit(data[slot].Value());
        data[slot].Reset();
        return error;
    });
    if (written == ErrorCode::None) {
        stage_ = BakeWorkerFailure::ComputeFailed;
    }

    return written;
}

ErrorCode BakeRunner::SampleVolumeUnits(Span<const uint32> batch, uint32 samples,
                                        Array<Optional<BakeVolumeUnitData>>& data) noexcept {
    if (!data.TryResize(batch.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (usize slot = 0; slot < batch.Size(); ++slot) {
        auto unit = BakeVolumeUnitData::TryMake(units_[batch[slot]], allocator_);
        if (!unit) {
            return unit.Error();
        }

        data[slot].Emplace(static_cast<BakeVolumeUnitData&&>(unit.Value()));
    }

    return AccumulateVolumeBatch(data, samples);
}

ErrorCode BakeRunner::AccumulateVolumeBatch(Array<Optional<BakeVolumeUnitData>>& data,
                                            uint32 samples) noexcept {
    using namespace BakeRunnerVolume_cpp;
    Array<PointJob> jobs(allocator_);
    for (usize slot = 0; slot < data.Size(); ++slot) {
        const auto points = static_cast<uint32>(data[slot].Value().points.Size());
        for (uint32 first = 0; first < points; first += PointsPerJob) {
            if (!jobs.TryPushBack(PointJob{static_cast<uint32>(slot), first})) {
                return ErrorCode::OutOfMemory;
            }
        }
    }

    return ForEach(jobs.Size(), [&](usize index) noexcept {
        const PointJob& job = jobs[index];
        BakeVolumeUnitData& unit = data[job.slot].Value();
        BakeVolumePoint points[PointsPerJob];
        for (uint32 offset = 0; offset < PointsPerJob; ++offset) {
            const uint32 point = job.firstPoint + offset;
            const uint32 brick =
                volumeBricks_[unit.unit.firstBrick + point / BakeVolumeBrickPoints];
            points[offset] = BakeVolumePointOf(volume_.grid, volume_.bricks[brick],
                                               point % BakeVolumeBrickPoints);
        }

        auto done = backend_->AccumulateVolume(
            Span<const BakeVolumePoint>(points), 0, samples,
            Span<BakeVolumeAccumulator>(unit.points.Data() + job.firstPoint, PointsPerJob),
            desc_.cancel);
        if (!done) {
            return done.Error();
        }

        AddProgress(VolumeWorkOf(PointsPerJob, samples));
        return ErrorCode::None;
    });
}

ErrorCode BakeRunner::WriteVolumeUnit(const BakeVolumeUnitData& data) noexcept {
    Array<uint8> bytes(allocator_);
    auto hash = WriteBakeVolumeUnitFile(HeaderOf(data.unit), data, bytes);
    return hash ? StoreUnit(data.unit.index, hash.Value(), data.SumSamples(), bytes.View())
                : hash.Error();
}

ErrorCode BakeRunner::FinishVolume() noexcept {
    if (volumeBricks_.IsEmpty()) {
        const ErrorCode error = store_.RemoveVolume(system_);
        stage_ = error == ErrorCode::None ? stage_ : BakeWorkerFailure::WriteFailed;
        return error;
    }

    BakeVolumeFinisher finisher(BakeVolumeFinisher::Input{.scene = scene_,
                                                          .sceneRevision = sceneRevision_,
                                                          .units = units_.View(),
                                                          .stored = stored_.View(),
                                                          .tree = volume_,
                                                          .bricks = volumeBricks_.View(),
                                                          .store = store_},
                                *this, allocator_);
    const ErrorCode error = finisher.Finish();
    if (error == ErrorCode::CorruptData) {
        RecordChangedUnit();
    }

    stage_ = finisher.HasWriteFailed() ? BakeWorkerFailure::WriteFailed : stage_;
    bakedVolume_ = finisher.Volume();
    return error;
}

} // namespace rocks::ignis
