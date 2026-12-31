#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <IgnisCore/Backend/BakeAllocationResult.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeVolumeUnitData.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Preview/BakePreviewTile.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisRunner/BakeRunDesc.h>
#include <Platform/Atomics.h>
#include <Progress/ProgressCounter.h>
#include <Task/WorkerScheduler.h>

#include "BakeDenoiser.h"
#include "BakeLightmapQueue.h"
#include "BakePreviewPublisher.h"
#include "BakeSampleIntervals.h"
#include "BakeUnitStore.h"
#include "FinishedAllocation.h"

namespace rocks::ignis {

// 굽기 한 번의 상태다(RunBake의 본체 — Docs/Design/Ignis 14.10.12·14.11.4절). 한 번만 돌린다.
// 정적 그림자의 조각은 자신이 나눈다(BakeWorkSplitter).
class BakeRunner final : private BakeWorkSplitter {
public:
    BakeRunner(const BakeRunDesc& desc, uint32 threads, uint64 budgetBytes,
               Allocator& allocator) noexcept
        : desc_(desc), threads_(threads), system_(allocator), budget_(budgetBytes),
          allocator_(allocator, budget_), store_(platform::PhysicalFileSystem(), desc.outDirectory),
          scheduler_(allocator), diagnostics_(allocator), scene_(allocator_), volume_(allocator_),
          volumeBricks_(allocator_), units_(allocator_), stored_(allocator_), pending_(allocator_),
          tiles_(allocator_), finished_(allocator_),
          preview_(store_, desc.preview, desc.hooks, system_), priority_(allocator),
          draftPoints_(allocator_) {
    }

    BakeWorkerExit Run() noexcept;

private:
    // 묶음 안 줄 하나다.
    struct RowJob {
        // 묶음 안 단위 순서다.
        uint32 slot = 0;
        uint32 row = 0;
    };

    // 묶음 안 볼륨 표본점 몇 개다.
    struct PointJob {
        uint32 slot = 0;
        uint32 firstPoint = 0;
    };

    // 할당 하나의 삼각형 목록이다.
    struct TileList {
        BakeTileTriangles tiles;
        // 마지막으로 쓴 묶음의 tileUse_다.
        uint64 lastUse = 0;
    };

    // 미리보기 tile 하나를 만들 값이다.
    struct PreviewSource {
        uint32 unit = 0;
        // 누적 값이다. nullptr이면 끝난 단위라 단위 파일에서 읽는다.
        const BakeUnitData* data = nullptr;
        // texel마다 쌓은 표본 수다.
        uint32 samples = 0;
    };

    ErrorCode Execute() noexcept;
    ErrorCode StartScheduler() noexcept;
    ErrorCode ReadScene() noexcept;
    ErrorCode ReadSceneFile(Array<uint8>& bytes) noexcept;
    ErrorCode MakeBackend() noexcept;
    // 백엔드에 장면을 준비한다. 두 번째부터는 아무것도 하지 않는다.
    ErrorCode PrepareBackend() noexcept;
    // 볼륨의 벽돌과 표본을 뽑을 벽돌을 정한다(Docs/Design/Ignis 14.18.6절). 단위 목록이 벽돌 수에
    // 달렸으므로 이어 구울 때도 늘 한다.
    ErrorCode PlanVolume() noexcept;
    ErrorCode RecordVolumePlan() noexcept;
    ErrorCode ListUnits() noexcept;
    ErrorCode FindFinishedUnits() noexcept;
    // kind인 단위의 앞선 결과를 stored_에 읽는다.
    ErrorCode LoadUnits(BakeWorkUnitKind kind) noexcept;
    ErrorCode ComputePending() noexcept;
    ErrorCode ComputeLightmaps(Span<const uint32> units) noexcept;
    ErrorCode ComputeShadow(uint32 unit) noexcept;
    ErrorCode ComputeDepthMap(uint32 unit) noexcept;
    ErrorCode ComputeVolume(Span<const uint32> units) noexcept;
    ErrorCode ComputeVolumeBatch(Span<const uint32> batch) noexcept;
    // 볼륨 단위들의 자료를 만들고 표본 samples개를 더한다.
    ErrorCode SampleVolumeUnits(Span<const uint32> batch, uint32 samples,
                                Array<Optional<BakeVolumeUnitData>>& data) noexcept;
    ErrorCode AccumulateVolumeBatch(Array<Optional<BakeVolumeUnitData>>& data,
                                    uint32 samples) noexcept;
    ErrorCode WriteVolumeUnit(const BakeVolumeUnitData& data) noexcept;
    // 진행률에 쓰는 단위 하나의 일이다.
    uint64 WorkOf(const BakeWorkUnit& unit) const noexcept;
    uint64 VolumeWorkOf(uint64 points, uint32 samples) const noexcept;
    // 한 묶음의 단위 수다.
    usize LightmapBatchUnits() const noexcept;
    usize VolumeBatchUnits() const noexcept;
    // queue는 batch를 꺼낸 대기열이다.
    ErrorCode ComputeBatch(Span<const uint32> batch, const BakeLightmapQueue& queue) noexcept;
    ErrorCode TryComputeBatch(Span<const uint32> batch, const BakeLightmapQueue& queue) noexcept;
    ErrorCode MakeUnits(Span<const uint32> batch, const BakeLightmapQueue& queue,
                        Array<Optional<BakeUnitData>>& data) noexcept;
    ErrorCode PrepareTiles(Span<const uint32> batch, const BakeLightmapQueue& queue) noexcept;
    // 남은 단위가 없는 할당의 목록을 버리고, 많아도 maxCount개만 남긴다. 이번 묶음의 것은 남긴다.
    void DropTiles(usize maxCount, const BakeLightmapQueue& queue) noexcept;
    ErrorCode AccumulateBatch(Array<Optional<BakeUnitData>>& data, uint32 firstSample,
                              uint32 sampleCount) noexcept;
    ErrorCode WriteUnit(const BakeUnitData& data) noexcept;
    // 그림자·깊이 맵 단위 하나를 쓰고 끝낸다. hash는 bytes를 만든 결과다.
    ErrorCode FinishWhole(uint32 unit, const Result<ContentHash>& hash,
                          Span<const uint8> bytes) noexcept;
    // 단위 파일을 쓰고 해시와 표본 수를 적는다.
    ErrorCode StoreUnit(uint32 unit, const ContentHash& hash, const BakeSampleTotals& totals,
                        Span<const uint8> bytes) noexcept;
    // 단위 count개를 쓴 뒤 진행을 세고 시험 고리를 본다.
    ErrorCode FinishUnits(usize count) noexcept;
    // 장면 설정이 고른 denoiser를 만든다. 없으면 IGN014다.
    ErrorCode MakeDenoiser() noexcept;
    // 단위 파일을 할당 파일로 바꾼다(Docs/Design/Ignis 14.15.2절).
    ErrorCode FinishAllocations() noexcept;
    // 볼륨 단위 파일을 볼륨 파일로 바꾼다(Docs/Design/Ignis 14.18.7절). 볼륨이 없으면 옛 파일을
    // 지운다.
    ErrorCode FinishVolume() noexcept;
    // 계산한 뒤에 단위 파일이 바뀌었음을 남긴다(IGN018).
    void RecordChangedUnit() noexcept;
    ErrorCode WriteResult() noexcept;

    // 아래는 진행 중 미리보기(Docs/Design/Ignis 14.20.3–14.20.5절)다. 미리보기의 실패는 굽기의
    // 실패가 아니라서, 돌려주는 오류는 취소와 표본 계산의 오류뿐이다.

    // 앞 굽기가 남긴 미리보기 파일을 지운다.
    void ClearOldPreviews() noexcept;
    // 모든 라이트맵과 볼륨을 적은 표본으로 한 번 굽고 낸다. 누적 값은 버린다.
    ErrorCode ComputeDraft() noexcept;
    ErrorCode DraftLightmaps() noexcept;
    ErrorCode DraftBatch(Span<const uint32> batch, const BakeLightmapQueue& queue) noexcept;
    ErrorCode DraftVolume() noexcept;
    ErrorCode WriteDraftVolume() noexcept;
    ErrorCode FillDraftVolume(BakeVolumeField& field) noexcept;
    // 초벌이 단위마다 고른 표본점을 본 계산까지 남긴다. 상한에 여유가 없으면 남기지 않는다.
    void KeepDraftPoints(Array<Optional<BakeUnitData>>& data) noexcept;
    // KeepDraftPoints가 남긴 것을 본 계산의 단위로 옮긴다.
    void TakeDraftPoints(Array<Optional<BakeUnitData>>& data) noexcept;
    // 초벌에서 단위 하나의 일이다.
    uint64 DraftWorkOf(const BakeWorkUnit& unit) const noexcept;
    // 본 계산의 표본 구간을 정한다. 나누면 단위마다 고른 표본점을 남긴다.
    BakeSampleIntervals PlanIntervals(Array<Optional<BakeUnitData>>& data) noexcept;
    // 본 계산의 구간 하나가 끝난 묶음을 낸다. 밀렸으면 가운데 구간은 내지 않는다.
    ErrorCode PublishBatch(const Array<Optional<BakeUnitData>>& data, uint32 samples) noexcept;
    ErrorCode PublishTiles(Span<const PreviewSource> sources) noexcept;
    ErrorCode WriteTiles(Span<const PreviewSource> sources) noexcept;
    ErrorCode MakePreviewTile(const PreviewSource& source, BakePreviewTile& out) noexcept;
    // 완성한 볼륨을 낸다. 초벌이 이미 완성 값이었으면 다시 내지 않는다.
    void PublishFinishedVolume() noexcept;
    // 낼 때 denoise하는 tile인지다. 마지막 단계까지 쌓은 것만, 설정이 켜 있을 때 한다.
    bool IsDenoised(const PreviewSource& source) const noexcept;
    void RefreshPriority() noexcept;
    // 미리보기를 멈추고 IGN045를 남긴다.
    void StopPreview(ErrorCode error) noexcept;
    void StopPreviewVolume(ErrorCode error) noexcept;
    void RecordPreviewFailure(ErrorCode error, bool isVolumeOnly) noexcept;
    // 시험 고리가 정한 수만큼 냈으면 먼저 구울 할당의 새 목록이나 취소를 기다린다.
    void RunPreviewHook() noexcept;

    ErrorCode StartProgress() noexcept;
    BakeUnitFileHeader HeaderOf(const BakeWorkUnit& unit) const noexcept;
    const BakeTileTriangles* TilesOf(uint32 allocation) const noexcept;
    // 시험 고리가 정한 자리면 그대로 한다. 취소면 Cancelled다.
    ErrorCode RunHooks() const noexcept;
    void CountWork() noexcept;
    void RecordFailure(ErrorCode error) noexcept;
    ErrorCode RecordMismatches() noexcept;
    ErrorCode RecordSamples(const BakeResultFile& result) noexcept;
    // IGN020과 IGN022를 남긴다. out에는 할당과 표본의 출처가 있다.
    ErrorCode RecordTotals(const BakeSampleTotals& totals, BakeRunDiagnostic out) noexcept;
    // IGN013을 남긴다.
    ErrorCode RecordInvalidTexels(uint32 allocation, const BakeAllocationResult& result) noexcept;

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override;
    void AddProgress(uint64 work) noexcept override;

    // body(번호)를 나눠 부른다. body는 ErrorCode를 돌려준다.
    template <typename Body>
    ErrorCode Split(usize count, const Body& body) noexcept;

    const BakeRunDesc& desc_;
    uint32 threads_;
    // 상한에 세지 않는 할당이다. 메모리가 모자란 뒤에도 진단을 남긴다.
    Allocator& system_;
    BakeMemoryBudget budget_;
    BakeBudgetAllocator allocator_;
    BakeUnitStore store_;
    WorkerScheduler scheduler_;
    bool isSchedulerStarted_ = false;
    Array<BakeRunDiagnostic> diagnostics_;
    // 실패하면 사유로 적는 지금 단계다.
    BakeWorkerFailure stage_ = BakeWorkerFailure::WriteFailed;
    BakeScene scene_;
    ContentHash sceneRevision_;
    // 백엔드는 장면을 가리키므로 장면보다 먼저 놓는다.
    UniquePtr<BakeBackend> backend_;
    // 백엔드를 돌려준 뒤에도 결과 파일에 쓴다.
    BakeBackendKind backendKind_ = BakeBackendKind::Cpu;
    uint32 backendVersion_ = 0;
    bool isBackendPrepared_ = false;
    BakeVolumeTree volume_;
    // 표본을 뽑을 벽돌의 번호(volume_.bricks)다. 볼륨 단위의 벽돌 번호는 이 안의 자리다.
    Array<uint32> volumeBricks_;
    // 벽돌이 없으면 0이다.
    ContentHash volumeHash_;
    Array<BakeWorkUnit> units_;
    // units_마다의 해시와 표본 수다.
    Array<StoredBakeUnit> stored_;
    UniquePtr<BakeDenoiser> denoiser_;
    // 계산할 단위의 번호다(오름차순이라 라이트맵 단위가 먼저다).
    Array<uint32> pending_;
    // 지금 묶음과 앞의 몇 묶음이 쓴 할당의 삼각형 목록이다.
    Array<TileList> tiles_;
    uint64 tileUse_ = 0;
    // 할당마다의 후처리 결과다.
    Array<FinishedAllocation> finished_;
    // 볼륨 파일의 해시다. 볼륨이 없으면 비어 있다.
    Optional<ContentHash> bakedVolume_;
    ProgressCounter counter_;
    uint32 targetSamples_ = 0;
    uint32 shadowSamples_ = 0;
    uint32 volumeSamples_ = 0;
    uint32 writtenUnits_ = 0;
    BakePreviewPublisher preview_;
    // 먼저 구울 할당이다. 중요한 것부터다.
    Array<uint32> priority_;
    bool hasWaitedForPriority_ = false;
    uint32 draftSamples_ = 0;
    uint32 draftVolumeSamples_ = 0;
    // 진행률의 총량에 넣은 초벌의 일이다.
    uint64 draftWork_ = 0;
    // 초벌이나 지금 묶음이 진행률에 더한 일이다.
    platform::Atomic<uint64> phaseWork_{0};
    // 표본을 다 더한 라이트맵 묶음의 수다(시험 고리).
    uint32 sampledBatches_ = 0;
    // 단위 번호마다 초벌이 고른 표본점과 그 byte의 합이다.
    Array<Optional<Array<uint8>>> draftPoints_;
    uint64 draftPointBytes_ = 0;
    // 실패를 이미 진단으로 남겼다. IGN017을 더하지 않는다.
    bool isFailureRecorded_ = false;
};

} // namespace rocks::ignis
