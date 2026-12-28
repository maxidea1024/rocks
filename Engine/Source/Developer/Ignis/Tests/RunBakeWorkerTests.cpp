// 부모 쪽 worker 실행 시험(Docs/Design/Ignis 14.10.12·14.10.13절): 실제 IgnisWorker를 띄워 성공,
// 강제 종료, 멈춤, 취소, 결과 불일치를 본다. worker 안의 시험은 IgnisRunner에 있다.
#include "../../IgnisCore/Tests/BakeFileTestScene.h"
#include "../../IgnisRunner/Tests/BakeRunFolder.h"

#include <Core/Memory/SystemAllocator.h>
#include <Ignis/MergeBakeRunDiagnostics.h>
#include <Ignis/RunBakeWorker.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <TestSupport/Test.h>

namespace rocks::run_bake_worker_tests_file {

namespace {

using ignis::BakeRunDiagnostic;
using ignis::BakeWorkerFailure;
using ignis::test::BakeFileTestScene;
using ignis::test::BakeRunFolder;

constexpr uint32 UnitCount = 20;
constexpr uint32 TotalUnits = UnitCount + BakeFileTestScene::VolumeUnits;
constexpr uint32 Samples = 2;
constexpr uint32 Threads = 2;
constexpr uint32 MemoryBudgetMiB = 512;
constexpr uint32 HookExitCode = 3;

// 장면을 쓴 폴더와 그 실행 입력이다.
class WorkerFixture {
public:
    explicit WorkerFixture(Allocator& allocator) noexcept
        : folder_(allocator), scene_(UnitCount, Samples, allocator) {
        CHECK(scene_.IsReady());
        CHECK(folder_.WriteScene(scene_.Scene()));
        auto revision = BakeSceneRevision(scene_.Scene());
        CHECK(revision);
        desc_.scenePath = folder_.ScenePath();
        desc_.outDirectory = folder_.Out();
        if (revision) {
            desc_.sceneRevision = revision.Value();
        }

        desc_.threads = Threads;
        desc_.memoryBudgetMiB = MemoryBudgetMiB;
    }

    BakeWorkerRunDesc& Desc() noexcept {
        return desc_;
    }

    BakeRunFolder& Folder() noexcept {
        return folder_;
    }

    BakeScene& Scene() noexcept {
        return scene_.Scene();
    }

private:
    BakeRunFolder folder_;
    BakeFileTestScene scene_;
    BakeWorkerRunDesc desc_;
};

bool IsWorkerFailure(const BakeWorkerRunResult& result, BakeWorkerFailure failure,
                     uint64 value) noexcept {
    return result.status == BakeWorkerRunStatus::Failed && result.diagnostics.Size() == 1 &&
           result.diagnostics[0].code == IgnisDiagnosticCode::WorkerFailed &&
           result.diagnostics[0].severity == IgnisDiagnosticSeverity::Error &&
           result.diagnostics[0].detail == static_cast<uint64>(failure) &&
           result.diagnostics[0].values[0] == value;
}

} // namespace

TEST(RunBakeWorker_ResumesAfterForcedExit) {
    SystemAllocator allocator;
    WorkerFixture fixture(allocator);
    // 첫 묶음을 쓴 뒤 정리 없이 죽는다.
    const StringView hooks[] = {"--test-hooks", "--test-exit-after=1"};
    fixture.Desc().extraArguments = Span<const StringView>(hooks);
    BakeWorkerRunResult result;
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(IsWorkerFailure(result, BakeWorkerFailure::Exited, HookExitCode));
    CHECK(fixture.Folder().UnitFileCount() < UnitCount);

    fixture.Desc().extraArguments = {};
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    REQUIRE(result.status == BakeWorkerRunStatus::Ok);
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.file.unitCount == TotalUnits);

    WorkerFixture once(allocator);
    BakeWorkerRunResult onceResult;
    REQUIRE(RunBakeWorker(once.Desc(), onceResult));
    REQUIRE(onceResult.status == BakeWorkerRunStatus::Ok);
    CHECK(onceResult.file.checksum == result.file.checksum);
    CHECK(BakeRunFolder::SameResults(fixture.Folder(), once.Folder(), TotalUnits));
}

TEST(RunBakeWorker_EndsStalledWorker) {
    SystemAllocator allocator;
    WorkerFixture fixture(allocator);
    // worker는 살아서 alive 줄을 내지만 일을 하지 않는다. 한도는 그 줄 간격(10초)보다 길어, 줄이
    // 오는 것만으로는 살았다고 보지 않는지 확인한다.
    constexpr uint32 StallLimit = 12'000;
    const StringView hooks[] = {"--test-hooks", "--test-hang-after=1"};
    fixture.Desc().extraArguments = Span<const StringView>(hooks);
    fixture.Desc().stallLimitMilliseconds = StallLimit;
    BakeWorkerRunResult result;
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(IsWorkerFailure(result, BakeWorkerFailure::Stalled, StallLimit));
}

TEST(RunBakeWorker_CancelIsNotFailure) {
    SystemAllocator allocator;
    WorkerFixture fixture(allocator);
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    (void)source.Value().Cancel();
    fixture.Desc().cancel = source.Value().Token();
    // worker는 우선순위가 낮아 바쁜 컴퓨터에서는 오래 CPU를 못 받는다. 그 시간에 결과가 달라지지
    // 않게 유예를 길게 둔다. 요청이 전달되면 바로 끝난다.
    fixture.Desc().cancelGraceMilliseconds = 100'000;
    // 취소가 닿기 전에 다 굽지 않도록 첫 묶음 뒤에 취소를 기다린다.
    const StringView hooks[] = {"--test-hooks", "--test-wait-cancel-after=1"};
    fixture.Desc().extraArguments = Span<const StringView>(hooks);
    BakeWorkerRunResult result;
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(result.status == BakeWorkerRunStatus::Cancelled);
    CHECK(!fixture.Folder().Has(ignis::BakeResultFileName));
    // 요청이 닿지 않아 강제로 끝난 worker는 이 파일을 쓰지 못한다.
    CHECK(fixture.Folder().Has(ignis::BakeDiagnosticFileName));
}

TEST(RunBakeWorker_IgnoresOldDiagnostics) {
    SystemAllocator allocator;
    WorkerFixture fixture(allocator);
    // 지난 굽기가 남긴 오류가 있고, 이번 worker는 폴더를 열기 전에 인자 오류로 끝난다.
    BakeRunDiagnostic old;
    old.code = IgnisDiagnosticCode::CpuMemoryBudgetExceeded;
    old.severity = IgnisDiagnosticSeverity::Error;
    auto text = ignis::WriteBakeDiagnosticFile(Span<const BakeRunDiagnostic>(&old, 1), allocator);
    REQUIRE(text);
    const StringView view = text.Value().View();
    REQUIRE(fixture.Folder().WriteOut(
        ignis::BakeDiagnosticFileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount())));
    const StringView unknown[] = {"--no-such-option"};
    fixture.Desc().extraArguments = Span<const StringView>(unknown);
    BakeWorkerRunResult result;
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(IsWorkerFailure(result, BakeWorkerFailure::Exited,
                          static_cast<uint64>(ignis::BakeWorkerExit::BadInput)));
}

TEST(RunBakeWorker_ReportsWrongResultAndMissingWorker) {
    SystemAllocator allocator;
    WorkerFixture fixture(allocator);
    // 부모가 준 장면과 다른 장면을 구우면 게시하지 않는다.
    fixture.Desc().sceneRevision.bytes[0] ^= 1;
    BakeWorkerRunResult result;
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(result.status == BakeWorkerRunStatus::Failed);
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].code == IgnisDiagnosticCode::ResultChecksumMismatch);

    fixture.Desc().workerPath = "no-such-worker.exe";
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    CHECK(result.status == BakeWorkerRunStatus::Failed);
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].detail == static_cast<uint64>(BakeWorkerFailure::NotStarted));

    // worker가 적은 이유가 있으면 종료 코드로 한 번 더 알리지 않는다.
    fixture.Desc().workerPath = {};
    fixture.Desc().scenePath = "no-such-scene.bin";
    REQUIRE(RunBakeWorker(fixture.Desc(), result));
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].detail == static_cast<uint64>(BakeWorkerFailure::SceneUnreadable));

    fixture.Desc().scenePath = {};
    CHECK(RunBakeWorker(fixture.Desc(), result).Error() == ErrorCode::InvalidArgument);
}

TEST(MergeBakeRunDiagnostics_NamesTheObject) {
    SystemAllocator allocator;
    BakeFileTestScene made(2, Samples, allocator);
    REQUIRE(made.IsReady());
    BakeExtractResult result;
    BakeScene& scene = result.scene;
    for (const BakeAllocation& allocation : made.Scene().allocations) {
        REQUIRE(scene.allocations.TryPushBack(allocation));
    }

    for (const BakeInstance& instance : made.Scene().instances) {
        REQUIRE(scene.instances.TryPushBack(instance));
    }

    EntityRef object(result.bakedObjects.GetAllocator());
    object.entity.low = 5;
    REQUIRE(result.bakedObjects.TryPushBack(static_cast<EntityRef&&>(object)));
    REQUIRE(result.allocationObjects.TryPushBack(0u));
    REQUIRE(result.allocationObjects.TryPushBack(0u));
    BakeDiagnostic existing(result.diagnostics.GetAllocator());
    existing.code = IgnisDiagnosticCode::MaterialTextureMissing;
    REQUIRE(result.diagnostics.TryPushBack(static_cast<BakeDiagnostic&&>(existing)));

    BakeRunDiagnostic items[2];
    items[0].code = IgnisDiagnosticCode::SamplesDiscarded;
    items[0].allocation = 1;
    items[0].detail = 9;
    items[0].values[0] = 90;
    items[1].code = IgnisDiagnosticCode::ResumeNotPossible;
    REQUIRE(MergeBakeRunDiagnostics(Span<const BakeRunDiagnostic>(items), result));
    REQUIRE(result.diagnostics.Size() == 3);
    const BakeDiagnostic& discarded = result.diagnostics[0];
    CHECK(discarded.code == IgnisDiagnosticCode::SamplesDiscarded);
    CHECK(discarded.object.entity.low == 5);
    CHECK((discarded.objectKey == scene.instances[scene.allocations[1].instance].key));
    CHECK(discarded.values[0] == 90);
    CHECK((result.diagnostics[1].object.entity == Guid{}));
    CHECK(result.diagnostics[2].code == IgnisDiagnosticCode::MaterialTextureMissing);

    items[0].allocation = 2;
    CHECK(MergeBakeRunDiagnostics(Span<const BakeRunDiagnostic>(items, 1), result).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(result.diagnostics.Size() == 3);
}

} // namespace rocks::run_bake_worker_tests_file
