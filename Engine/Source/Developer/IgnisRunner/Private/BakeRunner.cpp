#include "BakeRunner.h"

#include <Base/NumericLimits.h>
#include <Core/FileError.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeShadowDepthMap.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeStaticShadow.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <IgnisCore/Worker/BakeSampleSource.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <Platform/Thread.h>
#include <Progress/ProgressBindingSuspend.h>
#include <Progress/ProgressTaskHandle.h>
#include <Task/ParallelFor.h>
#include <stdlib.h>

#include "BakeFinisher.h"
#include "BakeVolumeFinisher.h"

namespace rocks::ignis {

namespace BakeRunner_cpp {

// 한 묶음의 최소 단위 수와 스레드마다의 단위 수다.
constexpr usize MinBatchUnits = 16;
constexpr usize BatchUnitsPerThread = 2;
// 미리보기를 낼 때의 최소 단위 수다. 묶음이 짧아야 먼저 구울 할당이 바뀐 것을 빨리 따라간다.
constexpr usize MinPreviewBatchUnits = 8;
// 남겨 두는 삼각형 목록의 수(묶음의 단위 수마다)다.
constexpr usize TileListsPerBatchUnit = 2;
constexpr int HookExitCode = 3;
constexpr uint32 HangSleepMilliseconds = 1000;
constexpr uint32 CancelPollMilliseconds = 1;
// 장면 파일을 이만큼씩 읽는다. 느린 디스크에서 큰 파일을 읽는 동안에도 일을 센다.
constexpr usize ReadChunkBytes = usize{64} << 20;
// 무효 texel이 덮인 texel의 3 / 4보다 많으면 알린다(IGN013). 바닥에 놓은 상자나 서로 겹친 벽의
// 묻힌 면은 알릴 일이 아니다.
constexpr uint64 InvalidTexelShare = 3;
constexpr uint64 CoveredTexelShare = 4;

} // namespace BakeRunner_cpp

template <typename Body>
ErrorCode BakeRunner::Split(usize count, const Body& body) noexcept {
    // 부른 스레드도 조각을 실행하므로 조각 안의 진행 구간이 이 작업에 섞이지 않게 한다.
    const ProgressBindingSuspend suspend;
    ParallelForOptions options;
    options.maxHelpers = threads_ - 1;
    auto done = ParallelFor(
        scheduler_, system_, count,
        [&](usize begin, usize end) noexcept {
            for (usize index = begin; index < end; ++index) {
                if (desc_.cancel.IsCancellationRequested()) {
                    return ErrorCode::Cancelled;
                }

                if (const ErrorCode error = body(index); error != ErrorCode::None) {
                    return error;
                }
            }

            return ErrorCode::None;
        },
        options);
    return done ? ErrorCode::None : done.Error();
}

ErrorCode BakeRunner::RunPieces(usize count, Piece piece, const void* body) noexcept {
    return Split(count, [&](usize index) noexcept {
        const ErrorCode error = piece(body, index);
        CountWork();
        return error;
    });
}

void BakeRunner::AddProgress(uint64 work) noexcept {
    (void)phaseWork_.FetchAdd<platform::MemoryOrder::Relaxed>(work);
    if (counter_.IsActive()) {
        counter_.Add(work);
    }
}

BakeWorkerExit BakeRunner::Run() noexcept {
    ErrorCode error = Execute();
    if (isSchedulerStarted_) {
        (void)scheduler_.Shutdown();
    }

    if (error != ErrorCode::None && error != ErrorCode::Cancelled && !isFailureRecorded_) {
        RecordFailure(error);
    }

    if (error == ErrorCode::None) {
        return BakeWorkerExit::Success;
    }

    // 성공한 경로는 result.rigr보다 먼저 썼다. 여기서 쓰지 못하면 부모가 종료 코드로 판단한다.
    (void)store_.WriteDiagnostics(diagnostics_.View(), system_);
    if (error == ErrorCode::Cancelled) {
        return BakeWorkerExit::Cancelled;
    }

    return stage_ == BakeWorkerFailure::SceneUnreadable && error != ErrorCode::OutOfMemory
               ? BakeWorkerExit::BadInput
               : BakeWorkerExit::Failed;
}

ErrorCode BakeRunner::Execute() noexcept {
    stage_ = BakeWorkerFailure::WriteFailed;
    if (const ErrorCode error = store_.Open(system_); error != ErrorCode::None) {
        return error;
    }

    ClearOldPreviews();
    stage_ = BakeWorkerFailure::SceneUnreadable;
    if (const ErrorCode error = ReadScene(); error != ErrorCode::None) {
        return error;
    }

    stage_ = BakeWorkerFailure::ComputeFailed;
    if (const ErrorCode error = StartScheduler(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = MakeDenoiser(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = MakeBackend(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = PlanVolume(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = ListUnits(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = FindFinishedUnits(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = StartProgress(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = ComputeDraft(); error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = ComputePending(); error != ErrorCode::None) {
        return error;
    }

    // 장면은 단위를 다 계산할 때까지만 백엔드가 쓴다. BVH의 메모리를 먼저 돌려준다.
    backend_.Reset();
    // 할당보다 먼저 끝내야 할당을 후처리하는 동안 완성한 볼륨이 미리 보인다.
    if (const ErrorCode error = FinishVolume(); error != ErrorCode::None) {
        return error;
    }

    PublishFinishedVolume();
    if (const ErrorCode error = FinishAllocations(); error != ErrorCode::None) {
        return error;
    }

    stage_ = BakeWorkerFailure::WriteFailed;
    return WriteResult();
}

ErrorCode BakeRunner::StartScheduler() noexcept {
    WorkerSchedulerConfig config;
    // 혼자 계산해도 scheduler는 worker가 하나 이상 있어야 한다. maxHelpers가 0이라 쓰지 않는다.
    config.workerCount = math::Max(threads_ - 1, 1u);
    auto started = scheduler_.Start(config);
    isSchedulerStarted_ = static_cast<bool>(started);
    return started ? ErrorCode::None : started.Error();
}

ErrorCode BakeRunner::ReadSceneFile(Array<uint8>& bytes) noexcept {
    platform::File file;
    if (auto opened = file.Open(platform::PhysicalFileSystem(), desc_.scenePath.Data(),
                                desc_.scenePath.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return FileErrorCode(opened);
    }

    uint64 size = 0;
    if (auto sized = file.Size(size); !sized) {
        return FileErrorCode(sized);
    }

    // 상한보다 큰 파일도 할당자가 거절하게 둔다. 그래야 메모리 상한 진단(IGN019)이 나온다.
    if (!bytes.TryResize(static_cast<usize>(size))) {
        return ErrorCode::OutOfMemory;
    }

    for (usize offset = 0; offset < bytes.Size();) {
        const usize count = math::Min(BakeRunner_cpp::ReadChunkBytes, bytes.Size() - offset);
        const platform::FileTransfer read = file.ReadExact(bytes.Data() + offset, count);
        if (!read.status) {
            return FileErrorCode(read.status);
        }

        offset += count;
        CountWork();
        if (desc_.cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::ReadScene() noexcept {
    Array<uint8> bytes(allocator_);
    if (const ErrorCode error = ReadSceneFile(bytes); error != ErrorCode::None) {
        return error;
    }

    auto revision = ReadBakeSceneRevision(bytes.View());
    if (!revision) {
        return revision.Error();
    }

    sceneRevision_ = revision.Value();
    if (auto read = ReadBakeScene(bytes.View(), scene_, desc_.workCounter); !read) {
        return read.Error();
    }

    targetSamples_ = BakeTargetSamples(scene_.settings);
    shadowSamples_ = BakeShadowSamples(scene_.settings);
    volumeSamples_ = BakeVolumeSamples(scene_.settings);
    draftSamples_ = BakeDraftSamples(targetSamples_);
    draftVolumeSamples_ = BakeDraftSamples(volumeSamples_);
    return ErrorCode::None;
}

ErrorCode BakeRunner::ListUnits() noexcept {
    auto units = ListBakeWorkUnits(scene_, static_cast<uint32>(volumeBricks_.Size()), allocator_);
    if (!units) {
        return units.Error();
    }

    units_ = static_cast<Array<BakeWorkUnit>&&>(units.Value());
    return ErrorCode::None;
}

BakeUnitFileHeader BakeRunner::HeaderOf(const BakeWorkUnit& unit) const noexcept {
    BakeUnitFileHeader out;
    out.sceneRevision = sceneRevision_;
    out.backend = backendKind_;
    out.backendVersion = backendVersion_;
    out.unit = unit;
    switch (unit.kind) {
    case BakeWorkUnitKind::Lightmap:
        out.hemispheres =
            BakeHemispheresOf(scene_.instances[scene_.allocations[unit.allocation].instance]);
        out.targetSamples = targetSamples_;
        break;
    case BakeWorkUnitKind::StaticShadow:
        // 양면 할당도 그림자 값은 한 벌이다.
        out.targetSamples = shadowSamples_;
        break;
    case BakeWorkUnitKind::ShadowDepthMap:
        out.targetSamples = 1;
        break;
    case BakeWorkUnitKind::VolumeBricks:
        out.hemispheres = BakeVolumeHemisphereCount;
        out.targetSamples = volumeSamples_;
        out.volumeTree = volumeHash_;
        break;
    }

    return out;
}

ErrorCode BakeRunner::MakeBackend() noexcept {
    if (desc_.backend != BakeBackendKind::Cpu) {
        return ErrorCode::Unsupported;
    }

    auto backend = MakeCpuBackend({.scheduler = &scheduler_,
                                   .budget = &budget_,
                                   .maxHelpers = threads_ - 1,
                                   .workCounter = desc_.workCounter},
                                  allocator_);
    if (!backend) {
        return backend.Error();
    }

    backend_ = static_cast<UniquePtr<BakeBackend>&&>(backend.Value());
    backendKind_ = backend_->Kind();
    backendVersion_ = backend_->Version();
    return ErrorCode::None;
}

ErrorCode BakeRunner::PrepareBackend() noexcept {
    if (isBackendPrepared_) {
        return ErrorCode::None;
    }

    if (auto prepared = backend_->Prepare(scene_, desc_.cancel); !prepared) {
        return prepared.Error();
    }

    isBackendPrepared_ = true;
    return ErrorCode::None;
}

ErrorCode BakeRunner::FindFinishedUnits() noexcept {
    if (const ErrorCode error =
            store_.RemoveStale(static_cast<uint32>(units_.Size()),
                               static_cast<uint32>(scene_.allocations.Size()), system_);
        error != ErrorCode::None) {
        stage_ = BakeWorkerFailure::WriteFailed;
        return error;
    }

    if (!stored_.TryResize(units_.Size())) {
        return ErrorCode::OutOfMemory;
    }

    constexpr BakeWorkUnitKind Kinds[] = {
        BakeWorkUnitKind::Lightmap, BakeWorkUnitKind::StaticShadow,
        BakeWorkUnitKind::ShadowDepthMap, BakeWorkUnitKind::VolumeBricks};
    for (const BakeWorkUnitKind kind : Kinds) {
        if (const ErrorCode error = LoadUnits(kind); error != ErrorCode::None) {
            return error;
        }
    }

    for (usize unit = 0; unit < stored_.Size(); ++unit) {
        if (!stored_[unit].isUsable && !pending_.TryPushBack(static_cast<uint32>(unit))) {
            return ErrorCode::OutOfMemory;
        }
    }

    return RecordMismatches();
}

ErrorCode BakeRunner::LoadUnits(BakeWorkUnitKind kind) noexcept {
    Array<uint32> units(allocator_);
    for (const BakeWorkUnit& unit : units_) {
        if (unit.kind == kind && !units.TryPushBack(uint32{unit.index})) {
            return ErrorCode::OutOfMemory;
        }
    }

    const uint32 lightCount = static_cast<uint32>(scene_.lights.Size());
    const auto load = [&](usize index) noexcept {
        const BakeWorkUnit& unit = units_[units[index]];
        const ErrorCode error =
            store_.Load(HeaderOf(unit), lightCount, stored_[unit.index], allocator_);
        CountWork();
        return error;
    };
    if (kind == BakeWorkUnitKind::Lightmap || kind == BakeWorkUnitKind::VolumeBricks) {
        return Split(units.Size(), load);
    }

    // 그림자 단위는 하나가 수백 MB일 수 있어 함께 읽으면 메모리 상한을 넘는다.
    for (usize index = 0; index < units.Size(); ++index) {
        if (desc_.cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }

        if (const ErrorCode error = load(index); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

uint64 BakeRunner::WorkOf(const BakeWorkUnit& unit) const noexcept {
    switch (unit.kind) {
    case BakeWorkUnitKind::Lightmap:
        return unit.rect.TexelCount() * targetSamples_;
    case BakeWorkUnitKind::StaticShadow:
        return MeasureBakeShadowWork(scene_, unit);
    case BakeWorkUnitKind::VolumeBricks:
        return VolumeWorkOf(uint64{unit.brickCount} * BakeVolumeBrickPoints, volumeSamples_);
    case BakeWorkUnitKind::ShadowDepthMap:
        break;
    }

    return unit.rect.TexelCount();
}

ErrorCode BakeRunner::StartProgress() noexcept {
    if (desc_.task == nullptr || !desc_.task->IsValid()) {
        return ErrorCode::None;
    }

    uint64 work = 0;
    for (const uint32 index : pending_) {
        work += WorkOf(units_[index]);
        draftWork_ += preview_.IsActive() ? DraftWorkOf(units_[index]) : 0;
    }

    work += draftWork_;

    for (const BakeAllocation& allocation : scene_.allocations) {
        work += WholeBakeAllocation(allocation).TexelCount() * BakeFinishWorkPerTexel;
    }

    work += BakeVolumeFinisher::WorkOf(volumeBricks_.Size());
    auto counter = ProgressCounter::ForTask(*desc_.task, work);
    if (!counter) {
        return counter.Error();
    }

    counter_ = static_cast<ProgressCounter&&>(counter.Value());
    return ErrorCode::None;
}

ErrorCode BakeRunner::ComputePending() noexcept {
    if (pending_.IsEmpty()) {
        return ErrorCode::None;
    }

    if (const ErrorCode error = PrepareBackend(); error != ErrorCode::None) {
        return error;
    }

    // 번호가 종류 순서라 라이트맵 단위가 앞에, 볼륨 단위가 뒤에 모여 있다.
    usize lightmaps = 0;
    while (lightmaps < pending_.Size() &&
           units_[pending_[lightmaps]].kind == BakeWorkUnitKind::Lightmap) {
        ++lightmaps;
    }

    if (const ErrorCode error = ComputeLightmaps(pending_.View().Slice(0, lightmaps));
        error != ErrorCode::None) {
        return error;
    }

    usize volumes = pending_.Size();
    while (volumes > lightmaps &&
           units_[pending_[volumes - 1]].kind == BakeWorkUnitKind::VolumeBricks) {
        --volumes;
    }

    for (usize index = lightmaps; index < volumes; ++index) {
        const uint32 unit = pending_[index];
        const ErrorCode error = units_[unit].kind == BakeWorkUnitKind::StaticShadow
                                    ? ComputeShadow(unit)
                                    : ComputeDepthMap(unit);
        if (error != ErrorCode::None) {
            return error;
        }
    }

    return ComputeVolume(pending_.View().Slice(volumes, pending_.Size() - volumes));
}

usize BakeRunner::LightmapBatchUnits() const noexcept {
    using namespace BakeRunner_cpp;
    return preview_.IsActive()
               ? math::Max(MinPreviewBatchUnits, static_cast<usize>(threads_))
               : math::Max(MinBatchUnits, static_cast<usize>(threads_) * BatchUnitsPerThread);
}

ErrorCode BakeRunner::ComputeLightmaps(Span<const uint32> units) noexcept {
    BakeLightmapQueue queue(allocator_);
    if (const ErrorCode error = queue.Fill(units_.View(), units, scene_.allocations.Size());
        error != ErrorCode::None) {
        return error;
    }

    Array<uint32> batch(allocator_);
    while (!queue.IsEmpty()) {
        RefreshPriority();
        if (const ErrorCode error = queue.Take(priority_.View(), LightmapBatchUnits(), batch);
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = ComputeBatch(batch.View(), queue); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = FinishUnits(batch.Size()); error != ErrorCode::None) {
            return error;
        }
    }

    // 묶음을 모두 끝냈으므로 남길 것이 없다.
    tiles_.Clear();
    draftPoints_.Empty();
    return ErrorCode::None;
}

ErrorCode BakeRunner::FinishUnits(usize count) noexcept {
    writtenUnits_ += static_cast<uint32>(count);
    return RunHooks();
}

ErrorCode BakeRunner::ComputeShadow(uint32 unit) noexcept {
    const BakeWorkUnit& target = units_[unit];
    auto tiles = BakeTileTriangles::TryMake(scene_, target.allocation, allocator_);
    if (!tiles) {
        return tiles.Error();
    }

    CountWork();
    auto data =
        BakeStaticShadow(scene_, target, tiles.Value(), *backend_, *this, desc_.cancel, allocator_);
    if (!data) {
        return data.Error();
    }

    Array<uint8> bytes(allocator_);
    const auto hash = WriteBakeShadowUnitFile(HeaderOf(target), data.Value(), bytes);
    return FinishWhole(unit, hash, bytes.View());
}

ErrorCode BakeRunner::ComputeDepthMap(uint32 unit) noexcept {
    const BakeWorkUnit& target = units_[unit];
    auto data = BakeShadowDepthMap(scene_, target, *backend_, *this, desc_.cancel, allocator_);
    if (!data) {
        return data.Error();
    }

    Array<uint8> bytes(allocator_);
    const auto hash = WriteBakeDepthMapUnitFile(HeaderOf(target), data.Value(), bytes);
    return FinishWhole(unit, hash, bytes.View());
}

ErrorCode BakeRunner::FinishWhole(uint32 unit, const Result<ContentHash>& hash,
                                  Span<const uint8> bytes) noexcept {
    stage_ = BakeWorkerFailure::WriteFailed;
    const ErrorCode error =
        hash ? StoreUnit(unit, hash.Value(), BakeSampleTotals{}, bytes) : hash.Error();
    if (error != ErrorCode::None) {
        return error;
    }

    stage_ = BakeWorkerFailure::ComputeFailed;
    CountWork();
    return FinishUnits(1);
}

ErrorCode BakeRunner::ComputeBatch(Span<const uint32> batch,
                                   const BakeLightmapQueue& queue) noexcept {
    phaseWork_.Store<platform::MemoryOrder::Relaxed>(0);
    const ErrorCode error = TryComputeBatch(batch, queue);
    if (error != ErrorCode::OutOfMemory || !preview_.IsActive()) {
        return error;
    }

    // 미리보기가 쥔 메모리 때문일 수 있다. 모두 놓고 묶음을 처음부터 한 번 더 한다. 그래도
    // 모자라면 미리보기를 끈 굽기도 모자란다.
    StopPreview(error);
    tiles_.Clear();
    counter_.AddTotal(phaseWork_.Load<platform::MemoryOrder::Relaxed>());
    stage_ = BakeWorkerFailure::ComputeFailed;
    return TryComputeBatch(batch, queue);
}

ErrorCode BakeRunner::TryComputeBatch(Span<const uint32> batch,
                                      const BakeLightmapQueue& queue) noexcept {
    Array<Optional<BakeUnitData>> data(allocator_);
    if (const ErrorCode error = MakeUnits(batch, queue, data); error != ErrorCode::None) {
        return error;
    }

    TakeDraftPoints(data);
    const BakeSampleIntervals intervals = PlanIntervals(data);
    uint32 firstSample = 0;
    for (uint32 index = 0; index < intervals.count; ++index) {
        const uint32 end = intervals.ends[index];
        if (const ErrorCode error = AccumulateBatch(data, firstSample, end - firstSample);
            error != ErrorCode::None) {
            return error;
        }

        firstSample = end;
        if (end == targetSamples_) {
            // 단위 파일을 쓰는 동안 미리보기를 끈 때보다 메모리를 더 쥐지 않게 한다.
            for (Optional<BakeUnitData>& unit : data) {
                unit.Value().DropOpenPoints();
            }
        }

        if (const ErrorCode error = PublishBatch(data, end); error != ErrorCode::None) {
            return error;
        }
    }

    ++sampledBatches_;
    if (sampledBatches_ == desc_.hooks.failBatchMemory) {
        return ErrorCode::OutOfMemory;
    }

    stage_ = BakeWorkerFailure::WriteFailed;
    const ErrorCode written = Split(batch.Size(), [&](usize slot) noexcept {
        const ErrorCode error = WriteUnit(data[slot].Value());
        data[slot].Reset();
        CountWork();
        return error;
    });
    if (written == ErrorCode::None) {
        stage_ = BakeWorkerFailure::ComputeFailed;
    }

    return written;
}

ErrorCode BakeRunner::MakeUnits(Span<const uint32> batch, const BakeLightmapQueue& queue,
                                Array<Optional<BakeUnitData>>& data) noexcept {
    if (const ErrorCode error = PrepareTiles(batch, queue); error != ErrorCode::None) {
        return error;
    }

    if (!data.TryResize(batch.Size())) {
        return ErrorCode::OutOfMemory;
    }

    return Split(batch.Size(), [&](usize slot) noexcept {
        const BakeWorkUnit& unit = units_[batch[slot]];
        auto unitData = MakeBakeUnitData(scene_, unit, *TilesOf(unit.allocation), allocator_);
        if (!unitData) {
            return unitData.Error();
        }

        data[slot].Emplace(static_cast<BakeUnitData&&>(unitData.Value()));
        CountWork();
        return ErrorCode::None;
    });
}

ErrorCode BakeRunner::PrepareTiles(Span<const uint32> batch,
                                   const BakeLightmapQueue& queue) noexcept {
    ++tileUse_;
    Array<uint32> missing(allocator_);
    for (const uint32 unit : batch) {
        const uint32 allocation = units_[unit].allocation;
        bool isListed = false;
        for (TileList& list : tiles_) {
            if (list.tiles.Allocation() == allocation) {
                list.lastUse = tileUse_;
                isListed = true;
            }
        }

        // 한 할당의 단위는 묶음 안에서 이어져 있다.
        isListed = isListed || (!missing.IsEmpty() && missing[missing.Size() - 1] == allocation);
        if (!isListed && !missing.TryPushBack(uint32{allocation})) {
            return ErrorCode::OutOfMemory;
        }
    }

    DropTiles(batch.Size() * BakeRunner_cpp::TileListsPerBatchUnit - missing.Size(), queue);
    Array<Optional<BakeTileTriangles>> made(allocator_);
    if (!made.TryResize(missing.Size())) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode error = Split(missing.Size(), [&](usize index) noexcept {
        auto tiles = BakeTileTriangles::TryMake(scene_, missing[index], allocator_);
        if (!tiles) {
            return tiles.Error();
        }

        made[index].Emplace(static_cast<BakeTileTriangles&&>(tiles.Value()));
        CountWork();
        return ErrorCode::None;
    });
    if (error != ErrorCode::None) {
        return error;
    }

    for (Optional<BakeTileTriangles>& tiles : made) {
        if (!tiles_.TryPushBack(
                TileList{static_cast<BakeTileTriangles&&>(tiles.Value()), tileUse_})) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

void BakeRunner::DropTiles(usize maxCount, const BakeLightmapQueue& queue) noexcept {
    for (usize index = tiles_.Size(); index > 0; --index) {
        const TileList& list = tiles_[index - 1];
        if (list.lastUse != tileUse_ && !queue.Has(list.tiles.Allocation())) {
            (void)tiles_.TryRemoveAtSwap(index - 1);
        }
    }

    // 먼저 구울 할당이 바뀌면 단위가 남은 할당의 목록이 쌓인다. 이번 묶음의 것은 묶음의 단위 수보다
    // 많지 않아 버리지 않는다.
    while (tiles_.Size() > maxCount) {
        usize oldest = 0;
        for (usize index = 1; index < tiles_.Size(); ++index) {
            oldest = tiles_[index].lastUse < tiles_[oldest].lastUse ? index : oldest;
        }

        (void)tiles_.TryRemoveAtSwap(oldest);
    }
}

const BakeTileTriangles* BakeRunner::TilesOf(uint32 allocation) const noexcept {
    for (const TileList& list : tiles_) {
        if (list.tiles.Allocation() == allocation) {
            return &list.tiles;
        }
    }

    return nullptr;
}

ErrorCode BakeRunner::AccumulateBatch(Array<Optional<BakeUnitData>>& data, uint32 firstSample,
                                      uint32 sampleCount) noexcept {
    // 단위로 나누면 라이트맵이 작은 장면에서 스레드가 논다.
    Array<RowJob> jobs(allocator_);
    for (usize slot = 0; slot < data.Size(); ++slot) {
        for (uint32 row = 0; row < data[slot].Value().unit.rect.height; ++row) {
            if (!jobs.TryPushBack(RowJob{static_cast<uint32>(slot), row})) {
                return ErrorCode::OutOfMemory;
            }
        }
    }

    return Split(jobs.Size(), [&](usize index) noexcept {
        const RowJob& job = jobs[index];
        BakeUnitData& unit = data[job.slot].Value();
        auto done = backend_->Accumulate(BakeRowRange{job.row, job.row + 1}, firstSample,
                                         sampleCount, unit, desc_.cancel);
        if (!done) {
            return done.Error();
        }

        AddProgress(uint64{unit.unit.rect.width} * sampleCount);
        return ErrorCode::None;
    });
}

ErrorCode BakeRunner::WriteUnit(const BakeUnitData& data) noexcept {
    Array<uint8> bytes(allocator_);
    auto hash = WriteBakeUnitFile(HeaderOf(data.unit), data, bytes);
    if (!hash) {
        return hash.Error();
    }

    return StoreUnit(data.unit.index, hash.Value(), SumBakeSamples(data), bytes.View());
}

ErrorCode BakeRunner::StoreUnit(uint32 unit, const ContentHash& hash,
                                const BakeSampleTotals& totals, Span<const uint8> bytes) noexcept {
    StoredBakeUnit& stored = stored_[unit];
    stored.isUsable = true;
    stored.hash = hash;
    stored.totals = totals;
    return store_.WriteUnit(unit, bytes, system_);
}

ErrorCode BakeRunner::MakeDenoiser() noexcept {
    auto made = MakeBakeDenoiser(scene_.settings, budget_, allocator_);
    if (made) {
        denoiser_ = static_cast<UniquePtr<BakeDenoiser>&&>(made.Value());
        return ErrorCode::None;
    }

    if (made.Error() == ErrorCode::Unsupported) {
        BakeRunDiagnostic out;
        out.code = IgnisDiagnosticCode::DenoiserMissing;
        out.severity = IgnisDiagnosticSeverity::Error;
        isFailureRecorded_ = static_cast<bool>(diagnostics_.TryPushBack(out));
    }

    return made.Error();
}

ErrorCode BakeRunner::FinishAllocations() noexcept {
    BakeFinisher finisher(BakeFinisher::Input{.scene = scene_,
                                              .sceneRevision = sceneRevision_,
                                              .units = units_.View(),
                                              .stored = stored_.View(),
                                              .denoiser = *denoiser_,
                                              .store = store_,
                                              .cancel = desc_.cancel,
                                              .threads = threads_},
                          *this, allocator_);
    if (const ErrorCode error = finisher.Prepare(); error != ErrorCode::None) {
        return error;
    }

    while (!finisher.IsDone()) {
        const ErrorCode error = finisher.FinishBatch();
        if (error == ErrorCode::CorruptData) {
            RecordChangedUnit();
        }

        if (error != ErrorCode::None) {
            stage_ = finisher.HasWriteFailed() ? BakeWorkerFailure::WriteFailed : stage_;
            return error;
        }

        if (finisher.WrittenCount() >= desc_.hooks.cancelAfterAllocations) {
            return ErrorCode::Cancelled;
        }
    }

    return finished_.TryAppend(finisher.Allocations()) ? ErrorCode::None : ErrorCode::OutOfMemory;
}

void BakeRunner::RecordChangedUnit() noexcept {
    // 다음 실행이 그 단위를 다시 계산한다.
    BakeRunDiagnostic out;
    out.code = IgnisDiagnosticCode::ResultChecksumMismatch;
    out.severity = IgnisDiagnosticSeverity::Error;
    isFailureRecorded_ = static_cast<bool>(diagnostics_.TryPushBack(out));
}

ErrorCode BakeRunner::WriteResult() noexcept {
    BakeResultFile result(system_);
    Array<ContentHash> hashes(system_);
    Array<ContentHash> allocationHashes(system_);
    if (!result.allocations.TryResize(scene_.allocations.Size()) ||
        !hashes.TryReserve(stored_.Size()) || !allocationHashes.TryReserve(finished_.Size()) ||
        !result.denoiser.TryAssign(denoiser_->Identity())) {
        return ErrorCode::OutOfMemory;
    }

    for (usize unit = 0; unit < stored_.Size(); ++unit) {
        // 표본 수는 라이트맵과 볼륨 단위만 센다.
        if (units_[unit].kind == BakeWorkUnitKind::Lightmap) {
            result.allocations[units_[unit].allocation].samples.Add(stored_[unit].totals);
        } else if (units_[unit].kind == BakeWorkUnitKind::VolumeBricks) {
            result.volumeSamples.Add(stored_[unit].totals);
        }

        if (!hashes.TryPushBack(stored_[unit].hash)) {
            return ErrorCode::OutOfMemory;
        }
    }

    for (usize index = 0; index < finished_.Size(); ++index) {
        const FinishedAllocation& finished = finished_[index];
        result.allocations[index].coveredTexels = finished.coveredTexels;
        result.allocations[index].invalidTexels = finished.invalidTexels;
        result.allocations[index].layers = finished.layers;
        (void)allocationHashes.TryPushBack(finished.hash);
    }

    result.sceneRevision = sceneRevision_;
    result.unitCount = static_cast<uint32>(units_.Size());
    result.backend = backendKind_;
    result.backendVersion = backendVersion_;
    result.volume = bakedVolume_;
    result.checksum = HashBakeResult(hashes.View(), allocationHashes.View(), result.volume);
    if (const ErrorCode error = RecordSamples(result); error != ErrorCode::None) {
        return error;
    }

    Array<uint8> bytes(system_);
    if (auto written = WriteBakeResultFile(result, bytes); !written) {
        return written.Error();
    }

    // 부모는 result.rigr이 있으면 나머지가 모두 있다고 본다.
    if (const ErrorCode error = store_.WriteDiagnostics(diagnostics_.View(), system_);
        error != ErrorCode::None) {
        return error;
    }

    return store_.WriteResult(bytes.View(), system_);
}

void BakeRunner::CountWork() noexcept {
    if (desc_.workCounter != nullptr) {
        (void)desc_.workCounter->FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }
}

ErrorCode BakeRunner::RunHooks() const noexcept {
    using namespace BakeRunner_cpp;
    const BakeRunHooks& hooks = desc_.hooks;
    if (writtenUnits_ >= hooks.exitAfterUnits) {
        _Exit(HookExitCode);
    }

    while (writtenUnits_ >= hooks.hangAfterUnits) {
        platform::SleepFor(HangSleepMilliseconds);
    }

    while (writtenUnits_ >= hooks.waitForCancelAfterUnits &&
           !desc_.cancel.IsCancellationRequested()) {
        platform::SleepFor(CancelPollMilliseconds);
    }

    return writtenUnits_ >= hooks.cancelAfterUnits ? ErrorCode::Cancelled : ErrorCode::None;
}

void BakeRunner::RecordFailure(ErrorCode error) noexcept {
    BakeRunDiagnostic out;
    out.severity = IgnisDiagnosticSeverity::Error;
    if (error == ErrorCode::OutOfMemory) {
        // 상한이 거절한 것이 아니면 OS가 거절한 것이라 더 달라고 한 양을 모른다(0).
        out.code = IgnisDiagnosticCode::CpuMemoryBudgetExceeded;
        out.detail = budget_.WasRefused() ? budget_.RefusedUsedBytes() : budget_.PeakBytes();
        out.values[0] = budget_.WasRefused() ? budget_.RefusedRequestBytes() : 0;
        out.values[1] = budget_.LimitBytes();
    } else {
        out.code = IgnisDiagnosticCode::WorkerFailed;
        out.detail = static_cast<uint64>(stage_);
        out.values[0] = static_cast<uint64>(error);
    }

    (void)diagnostics_.TryPushBack(out);
}

ErrorCode BakeRunner::RecordMismatches() noexcept {
    uint64 counts[BakeUnitFileFieldCount] = {};
    for (const StoredBakeUnit& stored : stored_) {
        ++counts[static_cast<usize>(stored.mismatch)];
    }

    for (usize field = 1; field < BakeUnitFileFieldCount; ++field) {
        if (counts[field] == 0) {
            continue;
        }

        BakeRunDiagnostic out;
        out.code = IgnisDiagnosticCode::ResumeNotPossible;
        out.severity = field == static_cast<usize>(BakeUnitFileField::Content)
                           ? IgnisDiagnosticSeverity::Warning
                           : IgnisDiagnosticSeverity::Info;
        out.detail = field;
        out.values[0] = counts[field];
        if (!diagnostics_.TryPushBack(out)) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::RecordSamples(const BakeResultFile& result) noexcept {
    for (usize index = 0; index < result.allocations.Size(); ++index) {
        const BakeAllocationResult& allocation = result.allocations[index];
        BakeRunDiagnostic out;
        out.allocation = static_cast<uint32>(index);
        out.values[1] = static_cast<uint64>(BakeSampleSource::Lightmap);
        ErrorCode error = RecordInvalidTexels(out.allocation, allocation);
        error = error == ErrorCode::None ? RecordTotals(allocation.samples, out) : error;
        if (error != ErrorCode::None) {
            return error;
        }
    }

    BakeRunDiagnostic out;
    out.values[1] = static_cast<uint64>(BakeSampleSource::Volume);
    return RecordTotals(result.volumeSamples, out);
}

ErrorCode BakeRunner::RecordTotals(const BakeSampleTotals& totals, BakeRunDiagnostic out) noexcept {
    if (totals.rejectedSamples > 0) {
        out.code = IgnisDiagnosticCode::SamplesDiscarded;
        out.severity = totals.rejectedSamples > totals.finishedSamples / BakeRejectedWarningDivisor
                           ? IgnisDiagnosticSeverity::Warning
                           : IgnisDiagnosticSeverity::Info;
        out.detail = totals.rejectedSamples;
        out.values[0] = totals.finishedSamples;
        if (!diagnostics_.TryPushBack(out)) {
            return ErrorCode::OutOfMemory;
        }
    }

    if (totals.overflowRays > 0) {
        out.code = IgnisDiagnosticCode::TranslucentLayersExceeded;
        out.severity = IgnisDiagnosticSeverity::Info;
        out.detail = totals.overflowRays;
        out.values[0] = 0;
        if (!diagnostics_.TryPushBack(out)) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeRunner::RecordInvalidTexels(uint32 allocation,
                                          const BakeAllocationResult& result) noexcept {
    using namespace BakeRunner_cpp;
    if (uint64{result.invalidTexels} * CoveredTexelShare <=
        uint64{result.coveredTexels} * InvalidTexelShare) {
        return ErrorCode::None;
    }

    BakeRunDiagnostic out;
    out.code = IgnisDiagnosticCode::ManyInvalidTexels;
    out.severity = IgnisDiagnosticSeverity::Warning;
    out.allocation = allocation;
    out.detail = result.invalidTexels;
    out.values[0] = result.coveredTexels;
    return diagnostics_.TryPushBack(out) ? ErrorCode::None : ErrorCode::OutOfMemory;
}

} // namespace rocks::ignis
