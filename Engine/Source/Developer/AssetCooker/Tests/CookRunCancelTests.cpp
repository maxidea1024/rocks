#include "CookRunScene.h"

#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 쿠킹 취소 시험이다(Docs/Design/AssetSystem 22.4.2절 5·8 AS5f2): 시작 전 취소(쿠킹할 패키지가
// 없으면 성공), 패키지마다의 모든 취소 지점(그 패키지까지 넘기고 Cancelled — 넘긴 것은 취소 없는
// 실행의 앞부분과 같다), 다른 스레드가 처리기 gate에서 멈춘 동안 표지를 세움, 표지가 서지 않으면
// 표지 없는 실행과 같은 결과. 모든 경우 이번 쿠킹이 연 패키지는 닫힌다. 시간에 기대지 않는다(gate와
// 처리기 호출 수로 순서를 정한다).
namespace rocks::test::cook_run_cancel_tests_file {

using namespace rocks::editor_set_test;

namespace {

// 쿠킹 대상 수(CookRunScene 기본 장면)다.
constexpr usize CancelTargetCount = 8;

// 처리기 첫 호출을 붙잡는 gate다: entered를 알리고 release를 기다린다.
struct CancelGate {
    platform::ManualResetEvent entered;
    platform::ManualResetEvent release;
};

// 기본 쿠킹을 하는 처리기다. cancelAt번째 호출(1부터 — 0은 끔)에서 그 쿠킹 전에 취소 표지를
// 세우고, gate가 있으면 첫 호출에서 gate에 멈춘다.
class CancelingProcessor final : public CookProcessor {
public:
    explicit CancelingProcessor(platform::Atomic<bool>& flag) noexcept : flag_(flag) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xCA9C, 1}, Guid{0xCA9C, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        ++calls_;
        if (calls_ == cancelAt_) {
            flag_.Store<platform::MemoryOrder::Release>(true);
        }

        if (gate_ != nullptr && calls_ == 1) {
            gate_->entered.Signal();
            (void)gate_->release.Wait();
        }

        return CookProcessor::Cook(context);
    }

    // 다음 실행을 준비한다: 호출 수와 표지를 되돌린다.
    void Arm(uint32 cancelAt, CancelGate* gate) noexcept {
        calls_ = 0;
        cancelAt_ = cancelAt;
        gate_ = gate;
        flag_.Store<platform::MemoryOrder::Release>(false);
    }

    uint32 Calls() const noexcept {
        return calls_;
    }

private:
    platform::Atomic<bool>& flag_;
    mutable uint32 calls_ = 0;
    uint32 cancelAt_ = 0;
    CancelGate* gate_ = nullptr;
};

bool SameRecord(const CookRunRecord& left, const CookRunRecord& right) noexcept {
    return left.asset == right.asset && left.hash == right.hash && left.cookKey == right.cookKey &&
           CookRunSameBytes(left.bytes, right.bytes);
}

// 다른 스레드 실행의 결과다. 장면(Registry 포함)은 그 스레드가 만들고 쓴다(Registry는 만든 스레드
// 전용). 시험 스레드는 Join 뒤에 이 칸만 읽는다.
struct ThreadedCancel {
    static void Entry(void* context) noexcept {
        auto& run = *static_cast<ThreadedCancel*>(context);
        AssetEnv env;
        CancelingProcessor processor(run.cancel);
        CookRunScene scene(env, false, &processor, false);
        run.ready = env.Ready() && scene.ready && scene.Prepare() &&
                    scene.targets.targets.Size() == CancelTargetCount;
        if (!run.ready) {
            // 시험 스레드가 entered를 기다리므로 실패도 알린다.
            run.gate.entered.Signal();
            return;
        }

        processor.Arm(0, &run.gate);
        CookRunOutput output(env.allocator);
        CookRunRequest request = scene.Request(output);
        request.cancel = &run.cancel;
        CookRunResult result(env.allocator);
        auto cooked = CookPackages(env.allocator, request, result);
        run.succeeded = static_cast<bool>(cooked);
        run.error = cooked ? ErrorCode::None : cooked.Error();
        run.records = output.records.Size();
        run.cooked = result.cooked;
        run.calls = processor.Calls();
        run.openAfter = scene.set.Count();
        // 처리기가 한 번도 불리지 않았어도 시험 스레드가 entered에서 멈추지 않게 끝에서도 알린다
        // (ManualResetEvent라 이미 알렸으면 그대로다).
        run.gate.entered.Signal();
    }

    CancelGate gate;
    platform::Atomic<bool> cancel{false};
    bool ready = false;
    bool succeeded = false;
    ErrorCode error = ErrorCode::None;
    usize records = 0;
    uint64 cooked = 0;
    uint32 calls = 0;
    usize openAfter = 0;
};

} // namespace

// 시작 전에 선 표지: 패키지를 하나도 시작하지 않고 Cancelled다(Put·열기·처리기 호출 없음, 수 0).
// 시작 때 열려 있던 패키지(Leaf)는 그대로이고 이번 쿠킹은 아무것도 열지 않는다. 쿠킹할 패키지가
// 없으면(모든 대상 재사용) 표지를 보지 않고 성공한다.
TEST(CookRun_CancelBeforeStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    platform::Atomic<bool> cancel{false};
    CancelingProcessor processor(cancel);
    CookRunScene scene(env, false, &processor, false);
    REQUIRE(scene.ready && scene.Prepare());
    REQUIRE(scene.targets.targets.Size() == CancelTargetCount);
    REQUIRE(scene.set.Open(FixedId(LeafId)));

    processor.Arm(0, nullptr);
    cancel.Store<platform::MemoryOrder::Release>(true);
    CookRunOutput output(env.allocator);
    CookRunRequest request = scene.Request(output);
    request.cancel = &cancel;
    CookRunResult result(env.allocator);
    auto cooked = CookPackages(env.allocator, request, result);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::Cancelled);
    CHECK(output.records.IsEmpty() && output.puts == 0);
    CHECK(result.cooked == 0 && result.opens == 0 && result.releases == 0);
    CHECK(result.diagnostics.IsEmpty());
    CHECK(processor.Calls() == 0);
    CHECK(scene.set.Count() == 1 && scene.set.At(0).id == FixedId(LeafId));

    // 모든 대상을 재사용하면 쿠킹할 패키지가 없다 — 선 표지와 무관하게 성공한다.
    Array<uint8> reuseAll(env.allocator);
    REQUIRE(reuseAll.TryResize(CancelTargetCount));
    for (uint8& reuse : reuseAll) {
        reuse = 1;
    }

    CookRunOutput skipped(env.allocator);
    CookRunRequest reused = scene.Request(skipped);
    reused.cancel = &cancel;
    reused.reuse = reuseAll.View();
    CookRunResult reusedResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, reused, reusedResult));
    CHECK(skipped.records.IsEmpty() && reusedResult.cooked == 0);
    CHECK(scene.set.Count() == 1);
}

// 모든 취소 지점(처리기 k번째 호출 안에서 표지를 세움 — k = 1..대상 수): k번째 패키지는 끝까지
// 쿠킹해 넘기고(처리기 한 번 안은 끊지 않는다) 다음 패키지 전에 Cancelled다. 넘긴 k개는 취소 없는
// 실행의 앞 k개와 같은 순서·byte·SHA-256·cookKey다. 그 뒤 패키지는 넘기지 않는다(처리기 호출 k번).
// 마지막 지점(대상 수)은 시작할 패키지가 남지 않아 성공이다. 이번 쿠킹이 연 패키지는 모두 닫힌다.
TEST(CookRun_CancelEveryPoint) {
    AssetEnv env;
    REQUIRE(env.Ready());
    platform::Atomic<bool> cancel{false};
    CancelingProcessor processor(cancel);
    CookRunScene scene(env, false, &processor, false);
    REQUIRE(scene.ready && scene.Prepare());
    REQUIRE(scene.targets.targets.Size() == CancelTargetCount);

    processor.Arm(0, nullptr);
    CookRunOutput baseline(env.allocator);
    CookRunResult baselineResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(baseline), baselineResult));
    REQUIRE(baseline.records.Size() == CancelTargetCount);
    REQUIRE(scene.set.Count() == 0);

    for (uint32 point = 1; point <= CancelTargetCount; ++point) {
        processor.Arm(point, nullptr);
        CookRunOutput output(env.allocator);
        CookRunRequest request = scene.Request(output);
        request.cancel = &cancel;
        CookRunResult result(env.allocator);
        auto cooked = CookPackages(env.allocator, request, result);
        if (point == CancelTargetCount) {
            // 마지막 패키지 뒤에는 시작할 패키지가 없다 — 표지를 보지 않고 성공한다.
            CHECK(cooked);
        } else {
            REQUIRE(!cooked);
            CHECK(cooked.Error() == ErrorCode::Cancelled);
        }

        CHECK(processor.Calls() == point);
        CHECK(result.cooked == point);
        REQUIRE(output.records.Size() == point);
        for (usize index = 0; index < point; ++index) {
            CHECK(SameRecord(output.records[index], baseline.records[index]));
        }

        CHECK(scene.set.Count() == 0);
    }
}

// 다른 스레드가 쿠킹하고 처리기 gate(첫 패키지)에서 멈춘 동안 시험 스레드가 표지를 세운다. gate를
// 풀면 첫 패키지는 끝까지 쿠킹해 넘기고 다음 패키지 전에 Cancelled다. 연 패키지는 닫힌다.
TEST(CookRun_CancelFromOtherThread) {
    ThreadedCancel run;
    platform::Thread worker;
    REQUIRE(worker.Start(&ThreadedCancel::Entry, &run) == platform::ThreadStatus::Success);
    // 단언 전에 표지·gate·Join을 끝낸다(실패해도 작업 스레드가 남지 않는다).
    const bool entered = run.gate.entered.Wait() == platform::WaitResult::Signaled;
    run.cancel.Store<platform::MemoryOrder::Release>(true);
    run.gate.release.Signal();
    REQUIRE(worker.Join() == platform::ThreadStatus::Success);
    REQUIRE(entered);

    REQUIRE(run.ready);
    CHECK(!run.succeeded);
    CHECK(run.error == ErrorCode::Cancelled);
    CHECK(run.calls == 1);
    CHECK(run.records == 1 && run.cooked == 1);
    CHECK(run.openAfter == 0);
}

// 서지 않은 표지는 표지 없는 실행과 같다: 같은 순서·byte·진단 수·열기 수다.
TEST(CookRun_CancelFlagClear) {
    AssetEnv env;
    REQUIRE(env.Ready());
    platform::Atomic<bool> cancel{false};
    CancelingProcessor processor(cancel);
    CookRunScene scene(env, false, &processor, false);
    REQUIRE(scene.ready && scene.Prepare());

    processor.Arm(0, nullptr);
    CookRunOutput plain(env.allocator);
    CookRunResult plainResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(plain), plainResult));

    processor.Arm(0, nullptr);
    CookRunOutput flagged(env.allocator);
    CookRunRequest request = scene.Request(flagged);
    request.cancel = &cancel;
    CookRunResult flaggedResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, request, flaggedResult));
    REQUIRE(flagged.records.Size() == plain.records.Size());
    CHECK(flagged.records.Size() == CancelTargetCount);
    for (usize index = 0; index < plain.records.Size(); ++index) {
        CHECK(SameRecord(flagged.records[index], plain.records[index]));
    }

    CHECK(flaggedResult.cooked == plainResult.cooked && flaggedResult.opens == plainResult.opens);
    CHECK(flaggedResult.diagnostics.Size() == plainResult.diagnostics.Size());
    CHECK(scene.set.Count() == 0);
}

} // namespace rocks::test::cook_run_cancel_tests_file
