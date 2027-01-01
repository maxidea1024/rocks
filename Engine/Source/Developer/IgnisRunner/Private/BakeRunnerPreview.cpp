// BakeRunner의 진행 중 미리보기 부분이다(Docs/Design/Ignis 14.20.3–14.20.5절).
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/LightmapLayersOf.h>
#include <IgnisCore/Lightmap/ResolveLightmapTexel.h>
#include <IgnisCore/Preview/BakePreviewFile.h>
#include <IgnisCore/Preview/EncodeBakePreviewTile.h>
#include <IgnisCore/Volume/BakedVolumeKey.h>
#include <Platform/Thread.h>

#include "BakeRunner.h"
#include "BuildBakedVolume.h"
#include "ReadStoredBakeUnit.h"
#include "SerialWorkSplitter.h"

namespace rocks::ignis {

namespace BakeRunnerPreview_cpp {

constexpr uint32 HookPollMilliseconds = 1;
// tile을 만드는 동안 texel마다 잡는 메모리다(값과 구멍을 메울 자리).
constexpr uint64 CallerBytesPerTexel = sizeof(LightmapTexelValue) + sizeof(uint32);
// 파일을 다 쓸 때까지 texel마다 남는 메모리의 어림값이다(half 여덟 개와 하늘 가림). 만든 tile과
// 파일의 byte가 함께 있다.
constexpr uint64 KeptBytesPerTexel = uint64{2} * (sizeof(uint16) * 8 + sizeof(uint32));

} // namespace BakeRunnerPreview_cpp

void BakeRunner::ClearOldPreviews() noexcept {
    // 미리보기를 쓰지 않는 굽기에서는 남아도 읽는 곳이 없다.
    if (const ErrorCode error = store_.ClearPreviews(system_);
        error != ErrorCode::None && preview_.IsActive()) {
        StopPreview(error);
    }
}

uint64 BakeRunner::DraftWorkOf(const BakeWorkUnit& unit) const noexcept {
    if (unit.kind == BakeWorkUnitKind::Lightmap) {
        return unit.rect.TexelCount() * draftSamples_;
    }

    return unit.kind == BakeWorkUnitKind::VolumeBricks
               ? VolumeWorkOf(uint64{unit.brickCount} * BakeVolumeBrickPoints, draftVolumeSamples_)
               : 0;
}

ErrorCode BakeRunner::ComputeDraft() noexcept {
    if (!preview_.IsActive()) {
        return ErrorCode::None;
    }

    phaseWork_.Store<platform::MemoryOrder::Relaxed>(0);
    if (const ErrorCode error = DraftLightmaps(); error == ErrorCode::OutOfMemory) {
        // 초벌은 없어도 되는 일이다. 본 계산은 쥔 것을 놓고 한다.
        StopPreview(error);
    } else if (error != ErrorCode::None) {
        return error;
    }

    // 이어 계산하는 묶음은 처음부터 다시 만든다.
    tiles_.Clear();
    if (const ErrorCode error = DraftVolume(); error != ErrorCode::None) {
        return error;
    }

    preview_.FinishDraft();
    // 멈춰서 하지 않은 몫도 끝낸 것으로 센다.
    AddProgress(draftWork_ -
                math::Min(draftWork_, phaseWork_.Load<platform::MemoryOrder::Relaxed>()));
    return ErrorCode::None;
}

ErrorCode BakeRunner::DraftLightmaps() noexcept {
    // 끝난 단위도 파일의 값으로 낸다. 그래야 이어 구울 때도 초벌이 모든 할당을 덮는다.
    Array<uint32> units(allocator_);
    for (const BakeWorkUnit& unit : units_) {
        if (unit.kind == BakeWorkUnitKind::Lightmap && !units.TryPushBack(uint32{unit.index})) {
            return ErrorCode::OutOfMemory;
        }
    }

    BakeLightmapQueue queue(allocator_);
    if (const ErrorCode error = queue.Fill(units_.View(), units.View(), scene_.allocations.Size());
        error != ErrorCode::None) {
        return error;
    }

    Array<uint32> batch(allocator_);
    while (preview_.IsActive() && !queue.IsEmpty()) {
        RefreshPriority();
        if (const ErrorCode error = queue.Take(priority_.View(), LightmapBatchUnits(), batch);
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = DraftBatch(batch.View(), queue); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::DraftBatch(Span<const uint32> batch,
                                 const BakeLightmapQueue& queue) noexcept {
    Array<uint32> pending(allocator_);
    for (const uint32 unit : batch) {
        if (!stored_[unit].isUsable && !pending.TryPushBack(uint32{unit})) {
            return ErrorCode::OutOfMemory;
        }
    }

    Array<Optional<BakeUnitData>> data(allocator_);
    if (!pending.IsEmpty()) {
        if (const ErrorCode error = PrepareBackend(); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = MakeUnits(pending.View(), queue, data);
            error != ErrorCode::None) {
            return error;
        }

        for (Optional<BakeUnitData>& unit : data) {
            // 자리가 없으면 본 계산이 표본점을 다시 고른다.
            if (unit.Value().KeepOpenPoints() != ErrorCode::None) {
                budget_.ForgetRefusal();
            }
        }

        if (const ErrorCode error = AccumulateBatch(data, 0, draftSamples_);
            error != ErrorCode::None) {
            return error;
        }

        KeepDraftPoints(data);
    }

    Array<PreviewSource> sources(allocator_);
    if (!sources.TryReserve(batch.Size())) {
        return ErrorCode::OutOfMemory;
    }

    usize slot = 0;
    for (const uint32 unit : batch) {
        if (stored_[unit].isUsable) {
            (void)sources.TryPushBack(PreviewSource{unit, nullptr, targetSamples_});
        } else {
            (void)sources.TryPushBack(PreviewSource{unit, &data[slot].Value(), draftSamples_});
            ++slot;
        }
    }

    return PublishTiles(sources.View());
}

void BakeRunner::KeepDraftPoints(Array<Optional<BakeUnitData>>& data) noexcept {
    if (draftPoints_.IsEmpty() && !draftPoints_.TryResize(units_.Size())) {
        budget_.ForgetRefusal();
        return;
    }

    for (Optional<BakeUnitData>& unit : data) {
        Array<uint8>& points = unit.Value().openPoints;
        // 본 계산도 초벌과 같은 크기의 묶음을 만드니 지금까지의 최대 사용량에서 상한까지 남은
        // 자리의 절반만 쓴다. 뒤의 묶음이 훨씬 커서 모자라면 ComputeBatch가 이것을 놓고 다시 한다.
        const uint64 peak = math::Min(budget_.PeakBytes(), budget_.LimitBytes());
        if (draftPointBytes_ + points.Size() <= (budget_.LimitBytes() - peak) / 2) {
            draftPointBytes_ += points.Size();
            draftPoints_[unit.Value().unit.index].Emplace(static_cast<Array<uint8>&&>(points));
        }
    }
}

void BakeRunner::TakeDraftPoints(Array<Optional<BakeUnitData>>& data) noexcept {
    for (usize slot = 0; !draftPoints_.IsEmpty() && slot < data.Size(); ++slot) {
        BakeUnitData& unit = data[slot].Value();
        Optional<Array<uint8>>& points = draftPoints_[unit.unit.index];
        if (points.HasValue()) {
            unit.openPoints = static_cast<Array<uint8>&&>(points.Value());
            points.Reset();
        }
    }
}

ErrorCode BakeRunner::DraftVolume() noexcept {
    if (volumeBricks_.IsEmpty() || !preview_.IsVolumeActive()) {
        return ErrorCode::None;
    }

    // 표본들을 쥔 채 계산하므로 본 계산보다 메모리를 더 쓴다. 그래서 계산의 실패도 굽기의 실패로
    // 보지 않는다. 메모리 때문이 아니면 본 계산에서 다시 드러난다.
    const ErrorCode error = WriteDraftVolume();
    if (error != ErrorCode::None && error != ErrorCode::Cancelled) {
        StopPreviewVolume(error);
        return ErrorCode::None;
    }

    RunPreviewHook();
    return error;
}

ErrorCode BakeRunner::WriteDraftVolume() noexcept {
    BakeVolumeField field(allocator_);
    if (const ErrorCode error = field.Prepare(volume_, volumeBricks_.View());
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = FillDraftVolume(field); error != ErrorCode::None) {
        return error;
    }

    // 결과로 다시 쓰지 않으므로 단위의 해시는 적지 않는다.
    BakedVolumeKey key;
    key.sceneRevision = sceneRevision_;
    key.postProcessVersion = BakePostProcessVersion;
    Array<uint8> bytes(allocator_);
    if (auto built = BuildBakedVolume(field, scene_, volume_, key, *this, bytes); !built) {
        return built.Error();
    }

    return preview_.WriteVolume(bytes.View());
}

ErrorCode BakeRunner::FillDraftVolume(BakeVolumeField& field) noexcept {
    Array<uint32> pending(allocator_);
    Array<uint32> finished(allocator_);
    for (const BakeWorkUnit& unit : units_) {
        if (unit.kind != BakeWorkUnitKind::VolumeBricks) {
            continue;
        }

        Array<uint32>& units = stored_[unit.index].isUsable ? finished : pending;
        if (!units.TryPushBack(uint32{unit.index})) {
            return ErrorCode::OutOfMemory;
        }
    }

    const ErrorCode read = ForEach(finished.Size(), [&](usize index) noexcept {
        const BakeWorkUnit& unit = units_[finished[index]];
        auto file =
            ReadStoredVolumeUnit(store_, scene_, unit, stored_[unit.index].hash, allocator_);
        if (!file) {
            return file.Error();
        }

        field.SetPoints(unit.firstBrick, file.Value().data.points.View());
        return ErrorCode::None;
    });
    if (read != ErrorCode::None || pending.IsEmpty()) {
        return read;
    }

    if (const ErrorCode error = PrepareBackend(); error != ErrorCode::None) {
        return error;
    }

    const usize batchUnits = VolumeBatchUnits();
    for (usize first = 0; first < pending.Size(); first += batchUnits) {
        const usize count = math::Min(batchUnits, pending.Size() - first);
        const Span<const uint32> batch = pending.View().Slice(first, count);
        Array<Optional<BakeVolumeUnitData>> data(allocator_);
        if (const ErrorCode error = SampleVolumeUnits(batch, draftVolumeSamples_, data);
            error != ErrorCode::None) {
            return error;
        }

        for (const Optional<BakeVolumeUnitData>& unit : data) {
            field.SetPoints(unit.Value().unit.firstBrick, unit.Value().points.View());
        }
    }

    return ErrorCode::None;
}

BakeSampleIntervals BakeRunner::PlanIntervals(Array<Optional<BakeUnitData>>& data) noexcept {
    if (!preview_.IsActive()) {
        return BakeSampleIntervals::Whole(targetSamples_);
    }

    const BakeSampleIntervals intervals =
        BakeSampleIntervals::ForPreview(targetSamples_, draftSamples_);
    if (intervals.count == 1) {
        return intervals;
    }

    for (Optional<BakeUnitData>& unit : data) {
        if (const ErrorCode error = unit.Value().KeepOpenPoints(); error != ErrorCode::None) {
            StopPreview(error);
            for (Optional<BakeUnitData>& kept : data) {
                kept.Value().DropOpenPoints();
            }

            return BakeSampleIntervals::Whole(targetSamples_);
        }
    }

    return intervals;
}

ErrorCode BakeRunner::PublishBatch(const Array<Optional<BakeUnitData>>& data,
                                   uint32 samples) noexcept {
    if (!preview_.IsActive() || (samples != targetSamples_ && preview_.IsBehind())) {
        return ErrorCode::None;
    }

    Array<PreviewSource> sources(allocator_);
    if (!sources.TryReserve(data.Size())) {
        StopPreview(ErrorCode::OutOfMemory);
        return ErrorCode::None;
    }

    for (const Optional<BakeUnitData>& unit : data) {
        (void)sources.TryPushBack(PreviewSource{unit.Value().unit.index, &unit.Value(), samples});
    }

    return PublishTiles(sources.View());
}

ErrorCode BakeRunner::PublishTiles(Span<const PreviewSource> sources) noexcept {
    for (usize first = 0; preview_.IsActive() && first < sources.Size();
         first += MaxBakePreviewTiles) {
        const usize count = math::Min(usize{MaxBakePreviewTiles}, sources.Size() - first);
        const ErrorCode error = WriteTiles(sources.Slice(first, count));
        // 필터는 남은 상한을 모두 쓸 수 있다. 쥐고 있으면 다음 묶음의 계산이 상한을 넘는다.
        denoiser_->ReleaseBatch();
        if (error == ErrorCode::Cancelled) {
            return error;
        }

        if (error != ErrorCode::None) {
            StopPreview(error);
            return ErrorCode::None;
        }

        RunPreviewHook();
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::WriteTiles(Span<const PreviewSource> sources) noexcept {
    using namespace BakeRunnerPreview_cpp;
    usize parallel = sources.Size();
    bool hasDenoised = false;
    // 끝난 단위를 읽는 동안 파일의 byte와 푼 누적 값이 함께 있다.
    uint64 storedBytes = 0;
    for (const PreviewSource& source : sources) {
        hasDenoised = hasDenoised || IsDenoised(source);
        if (source.data == nullptr) {
            // 라이트맵 단위의 크기는 광원 수와 관계없다.
            constexpr uint32 NoLights = 0;
            storedBytes = math::Max(
                storedBytes,
                uint64{2} * MaxBakeUnitFileBytes(HeaderOf(units_[source.unit]), NoLights));
        }
    }

    if (hasDenoised) {
        const BakeImageSize size{BakeTileSize, BakeTileSize};
        BakeDenoiseBatch batch;
        batch.images = Span<const BakeImageSize>(&size, 1);
        batch.parallel = math::Min(static_cast<uint32>(sources.Size()), threads_);
        batch.callerBytes = size.TexelCount() * KeptBytesPerTexel * sources.Size();
        batch.callerBytesPerImage = size.TexelCount() * CallerBytesPerTexel + storedBytes;
        auto ready = denoiser_->PrepareBatch(batch);
        if (!ready) {
            return ready.Error();
        }

        // 함께 거를 수가 스레드보다 적으면 그만큼씩 나눠, 기다리는 tile이 메모리를 잡지 않게 한다.
        parallel = ready.Value() < batch.parallel ? ready.Value() : parallel;
    }

    BakePreviewFile file(allocator_);
    file.sceneRevision = sceneRevision_;
    file.number = preview_.NextNumber();
    if (!file.tiles.TryReserve(sources.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (usize index = 0; index < sources.Size(); ++index) {
        (void)file.tiles.TryPushBack(BakePreviewTile(allocator_));
    }

    for (usize first = 0; first < sources.Size(); first += parallel) {
        const usize count = math::Min(parallel, sources.Size() - first);
        const ErrorCode error = ForEach(count, [&](usize index) noexcept {
            return MakePreviewTile(sources[first + index], file.tiles[first + index]);
        });
        if (error != ErrorCode::None) {
            return error;
        }
    }

    Array<uint8> bytes(allocator_);
    if (auto written = WriteBakePreviewFile(file, bytes); !written) {
        return written.Error();
    }

    return preview_.WriteTiles(bytes.View());
}

ErrorCode BakeRunner::MakePreviewTile(const PreviewSource& source, BakePreviewTile& out) noexcept {
    const BakeWorkUnit& unit = units_[source.unit];
    Array<LightmapTexelValue> texels(allocator_);
    if (!texels.TryResize(static_cast<usize>(unit.rect.TexelCount()))) {
        return ErrorCode::OutOfMemory;
    }

    const auto resolve = [&](Span<const BakeTexelAccumulator> values, uint32 hemispheres) noexcept {
        for (usize texel = 0; texel < texels.Size(); ++texel) {
            texels[texel] = ConvertLightmapTexel(
                ResolveLightmapTexel(values.Slice(texel * hemispheres, hemispheres)));
        }
    };
    if (source.data != nullptr) {
        resolve(source.data->texels.View(), source.data->hemispheres);
    } else {
        auto file =
            ReadStoredLightmapUnit(store_, scene_, unit, stored_[source.unit].hash, allocator_);
        if (!file) {
            return file.Error();
        }

        resolve(file.Value().texels.View(), file.Value().header.hemispheres);
    }

    const LightmapLayers layers = LightmapLayersOf(scene_);
    SerialWorkSplitter splitter(*this, desc_.cancel);
    if (IsDenoised(source)) {
        if (const ErrorCode error = denoiser_->Denoise(
                BakeDenoiseImage{texels, unit.rect.width, unit.rect.height, layers}, splitter,
                allocator_);
            error != ErrorCode::None) {
            return error;
        }
    }

    out.allocation = unit.allocation;
    out.rect = unit.rect;
    out.sampleCount = source.samples;
    return EncodeBakePreviewTile(texels.View(), layers.skyOcclusion, splitter, out);
}

bool BakeRunner::IsDenoised(const PreviewSource& source) const noexcept {
    return source.samples == targetSamples_ &&
           scene_.settings.denoise == LightBakeDenoiseMode::DuringInteractivePreview;
}

void BakeRunner::PublishFinishedVolume() noexcept {
    if (!bakedVolume_.HasValue() || !preview_.IsVolumeActive() || pending_.IsEmpty() ||
        units_[pending_[pending_.Size() - 1]].kind != BakeWorkUnitKind::VolumeBricks) {
        return;
    }

    Array<uint8> bytes(allocator_);
    ErrorCode error =
        store_.ReadVolume(static_cast<uint32>(volumeBricks_.Size()), bytes, allocator_);
    error = error == ErrorCode::None ? preview_.WriteVolume(bytes.View()) : error;
    if (error != ErrorCode::None) {
        StopPreviewVolume(error);
        return;
    }

    RunPreviewHook();
}

void BakeRunner::RefreshPriority() noexcept {
    if (desc_.preview != nullptr) {
        (void)desc_.preview->TakePriority(priority_);
    }
}

void BakeRunner::StopPreview(ErrorCode error) noexcept {
    preview_.Stop();
    draftPoints_.Empty();
    RecordPreviewFailure(error, false);
}

void BakeRunner::StopPreviewVolume(ErrorCode error) noexcept {
    preview_.StopVolume();
    RecordPreviewFailure(error, true);
}

void BakeRunner::RecordPreviewFailure(ErrorCode error, bool isVolumeOnly) noexcept {
    // 뒤에 굽기가 메모리로 실패하면 그때의 거절이 진단에 남아야 한다.
    budget_.ForgetRefusal();
    BakeRunDiagnostic out;
    out.code = IgnisDiagnosticCode::PreviewStopped;
    out.severity = IgnisDiagnosticSeverity::Warning;
    out.detail = static_cast<uint64>(error);
    out.values[0] = isVolumeOnly ? 1 : 0;
    // 진단을 남길 메모리도 없으면 굽기가 곧 같은 까닭으로 실패한다.
    (void)diagnostics_.TryPushBack(out);
}

void BakeRunner::RunPreviewHook() noexcept {
    if (hasWaitedForPriority_ ||
        preview_.WrittenCount() < desc_.hooks.waitForPriorityAfterPreviews) {
        return;
    }

    hasWaitedForPriority_ = true;
    while (!desc_.preview->TakePriority(priority_) && !desc_.cancel.IsCancellationRequested()) {
        platform::SleepFor(BakeRunnerPreview_cpp::HookPollMilliseconds);
    }
}

} // namespace rocks::ignis
