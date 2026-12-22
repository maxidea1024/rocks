#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisRunner/BakeRunDesc.h>
#include <Progress/ProgressCounter.h>
#include <Task/WorkerScheduler.h>

#include "BakeUnitStore.h"

namespace rocks::ignis {

// 굽기 한 번의 상태다(RunBake의 본체 — Docs/Design/Ignis 14.10.12절). 한 번만 돌린다.
class BakeRunner {
public:
    BakeRunner(const BakeRunDesc& desc, uint32 threads, uint64 budgetBytes,
               Allocator& allocator) noexcept
        : desc_(desc), threads_(threads), system_(allocator), budget_(budgetBytes),
          allocator_(allocator, budget_), store_(platform::PhysicalFileSystem(), desc.outDirectory),
          scheduler_(allocator), diagnostics_(allocator), scene_(allocator_), units_(allocator_),
          stored_(allocator_), pending_(allocator_), tiles_(allocator_) {
    }

    BakeWorkerExit Run() noexcept;

private:
    // 묶음 안 줄 하나다.
    struct RowJob {
        // 묶음 안 단위 순서다.
        uint32 slot = 0;
        uint32 row = 0;
    };

    ErrorCode Execute() noexcept;
    ErrorCode StartScheduler() noexcept;
    ErrorCode ReadScene() noexcept;
    ErrorCode ReadSceneFile(Array<uint8>& bytes) noexcept;
    ErrorCode FindFinishedUnits() noexcept;
    ErrorCode ComputePending() noexcept;
    ErrorCode ComputeBatch(Span<const uint32> batch) noexcept;
    ErrorCode PrepareTiles(Span<const uint32> batch) noexcept;
    ErrorCode AccumulateBatch(Array<Optional<BakeUnitData>>& data) noexcept;
    ErrorCode WriteUnit(const BakeUnitData& data) noexcept;
    ErrorCode WriteResult() noexcept;

    ErrorCode StartProgress() noexcept;
    BakeUnitFileHeader HeaderOf(const BakeWorkUnit& unit) const noexcept;
    const BakeTileTriangles* TilesOf(uint32 allocation) const noexcept;
    // 시험 고리가 정한 자리면 그대로 한다. 취소면 Cancelled다.
    ErrorCode RunHooks() const noexcept;
    void CountWork() noexcept;
    void RecordFailure(ErrorCode error) noexcept;
    ErrorCode RecordMismatches() noexcept;
    ErrorCode RecordSamples(Span<const BakeSampleTotals> allocations) noexcept;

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
    Array<BakeWorkUnit> units_;
    // units_마다의 해시와 표본 수다.
    Array<StoredBakeUnit> stored_;
    // 계산할 단위의 번호다(오름차순).
    Array<uint32> pending_;
    // 지금 묶음이 쓰는 할당의 삼각형 목록이다.
    Array<BakeTileTriangles> tiles_;
    ProgressCounter counter_;
    uint32 targetSamples_ = 0;
    uint32 writtenUnits_ = 0;
};

} // namespace rocks::ignis
