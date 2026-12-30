#pragma once

#include "../../AssetDatabase/Tests/LockedFileSystem.h"
#include "../Private/EditorAssetSourceImpl.h"
#include "EditorAssetSourceDeliverSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>

// 준비 스레드(Thread 방식) 시험 지원이다(Docs/Design/AssetSystem 22.4.2 9 AS5f3b): 처리기 gate(정한
// 호출에서 멈췄음을 알리고 풀릴 때까지 기다림), Game 스레드 할당만 세는 실패 주입, 원천만 쓰는
// 처리기 표·잠금 파일 시스템을 둔 장면, 완료 대기(원천 시험 전용 friend). 순서는 gate와 완료 신호로
// 정한다(시간에 기대지 않는다).
namespace rocks {

// 원천 시험 전용 접근이다(EditorAssetSource의 friend — 공개 API를 늘리지 않는다).
class EditorAssetSourceTestAccess {
public:
    // 넘긴 일이 끝나기를 기다린다(완료 신호 — 거두지 않는다. Tick·Pump가 거둔다). 일이 없거나
    // Inline이면 바로 돌아온다.
    static void WaitPrepared(EditorAssetSource& source) noexcept {
        EditorAssetSource::Impl& impl = *source.impl_;
        if (!impl.job.active || impl.config.prepareMode != EditorPrepareMode::Thread) {
            return;
        }

        EditorPrepareWorker& worker = impl.worker;
        platform::LockGuard lock(worker.gate);
        while (!worker.done) {
            ROCKS_ASSERT(worker.changed.Wait(worker.gate) != platform::WaitResult::Failed);
        }
    }

    // 클래스 기본값 표의 행 수다(일이 없을 때 읽는다).
    static usize ClassDefaultRows(const EditorAssetSource& source) noexcept {
        return source.impl_->classDefaults.rows.Size();
    }

    // Game이 끝나지 않은 일을 기다리기 시작하기를 기다린다(helper 스레드에서 부른다 — 표지
    // gameWaiting, 시간 없음). 그 뒤 처리기 gate를 풀면 Game은 기다리는 분기를 지난다(22.4.2 9
    // AS5f4). 표지를 봤으면 참이다. Game이 기다리지 않고 돌아왔으면 StopGameWaiting이 stop을 세워
    // 거짓으로 돌아오게 한다(검출이 빠져도 helper가 멈추지 않는다).
    static bool WaitGameWaiting(EditorAssetSource& source, const bool& stop) noexcept {
        EditorPrepareWorker& worker = source.impl_->worker;
        platform::LockGuard lock(worker.gate);
        while (!worker.gameWaiting && !stop) {
            ROCKS_ASSERT(worker.changed.Wait(worker.gate) != platform::WaitResult::Failed);
        }

        return worker.gameWaiting;
    }

    // WaitGameWaiting을 끝낸다(Game 스레드에서 — stop을 gate 안에서 세우고 알린다).
    static void StopGameWaiting(EditorAssetSource& source, bool& stop) noexcept {
        EditorPrepareWorker& worker = source.impl_->worker;
        platform::LockGuard lock(worker.gate);
        stop = true;
        worker.changed.NotifyAll();
    }
};

} // namespace rocks

namespace rocks::editor_source_test {

// 처리기 gate다: 멈춘 호출이 entered를 알리고 release를 기다린다.
struct PrepareGate {
    platform::ManualResetEvent entered;
    platform::ManualResetEvent release;
};

// 범위를 나갈 때 gate를 푸는 지킴이다. gate는 원천보다 먼저, 지킴이는 원천보다 뒤에 선언한다 —
// 시험이 단언 실패로 일찍 돌아와도 원천 파괴(join) 전에 gate가 풀려 멈추지 않는다.
class PrepareGateGuard {
public:
    explicit PrepareGateGuard(PrepareGate& gate) noexcept : gate_(gate) {
    }

    ~PrepareGateGuard() {
        gate_.release.Signal();
    }

    PrepareGateGuard(const PrepareGateGuard&) = delete;
    PrepareGateGuard& operator=(const PrepareGateGuard&) = delete;

private:
    PrepareGate& gate_;
};

// 기본 쿠킹을 하는 처리기다(식별은 기본 처리기와 같다 — 쿠킹 키가 셸 처리기와 같다). Arm으로 정한
// 호출(1부터 — 0은 끔)에서 gate에 멈춘다. 호출 수는 준비 스레드가 쓰고 시험은 완료 뒤 읽는다.
class GatedProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        const uint32 call = calls_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1) + 1;
        if (gate_ != nullptr && call == stopAt_) {
            gate_->entered.Signal();
            (void)gate_->release.Wait();
        }

        if (context.entry != nullptr && !context.entry->copyOf.IsNull()) {
            lastCopy_ = context.entry->id;
            lastCopyOf_ = context.entry->copyOf;
            lastUse_ = context.entry->copyUse;
        }

        return CookProcessor::Cook(context);
    }

    // 마지막에 쿠킹한 미리보기 사본과, 그 스냅숏 항목이 가리키는 원본이다(완료 뒤 읽는다).
    AssetId LastCopy() const noexcept {
        return lastCopy_;
    }

    AssetId LastCopyOf() const noexcept {
        return lastCopyOf_;
    }

    AssetCopyUse LastUse() const noexcept {
        return lastUse_;
    }

    // 다음 쿠킹의 멈출 호출을 정한다(일이 없을 때 부른다 — 호출 수를 0으로 되돌린다).
    void Arm(uint32 stopAt, PrepareGate* gate) noexcept {
        calls_.Store<platform::MemoryOrder::Release>(0);
        stopAt_ = stopAt;
        gate_ = gate;
    }

    uint32 Calls() const noexcept {
        return calls_.Load<platform::MemoryOrder::Acquire>();
    }

private:
    mutable platform::Atomic<uint32> calls_{0};
    mutable AssetId lastCopy_{};
    mutable AssetId lastCopyOf_{};
    mutable AssetCopyUse lastUse_{};
    uint32 stopAt_ = 0;
    PrepareGate* gate_ = nullptr;
};

// 한 스레드의 할당만 세어 실패시키는 allocator다(나머지 스레드는 그대로 넘긴다). 준비 스레드가
// 쉬는 구간(넘기기 — 스냅숏 갱신)의 Game 할당 실패를 결정적으로 주입한다(22.4.2 1). 주입한 스레드가
// 아닌 스레드는 표지만 읽는다.
class ThreadFailAllocator final : public Allocator {
public:
    explicit ThreadFailAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    ThreadFailAllocator(const ThreadFailAllocator&) = delete;
    ThreadFailAllocator& operator=(const ThreadFailAllocator&) = delete;

    // 부른 스레드의 oneBasedAttempt번째 할당 하나만 실패한다.
    void FailOnAttempt(uint64 oneBasedAttempt) noexcept {
        Arm(oneBasedAttempt, false);
    }

    // 부른 스레드의 oneBasedAttempt번째부터 DisableFailure까지 모든 할당이 실패한다.
    void FailFromAttempt(uint64 oneBasedAttempt) noexcept {
        Arm(oneBasedAttempt, true);
    }

    // 겨눈 실패 지점에 닿았는가이다(주입한 스레드가 아니면 완료 신호 뒤에 읽는다).
    bool Fired() const noexcept {
        return failureAttempt_ != 0 && attempts_ >= failureAttempt_;
    }

    // 마지막으로 실패시킨 할당의 tag다(Fired와 같이 읽는다).
    uint32 FailedTag() const noexcept {
        return failedTag_;
    }

    // 주입한 스레드에서 부른다(다른 스레드면 그 스레드의 할당이 끝난 뒤 — 완료 신호 뒤).
    void DisableFailure() noexcept {
        thread_.Store<platform::MemoryOrder::Release>(0);
        failureAttempt_ = 0;
        attempts_ = 0;
        failedTag_ = 0;
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (thread_.Load<platform::MemoryOrder::Acquire>() == platform::CurrentThreadId()) {
            ++attempts_;
            if (attempts_ == failureAttempt_ || (persistent_ && attempts_ > failureAttempt_)) {
                failedTag_ = tag;
                return Result<void*>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

private:
    void Arm(uint64 oneBasedAttempt, bool persistent) noexcept {
        attempts_ = 0;
        failedTag_ = 0;
        failureAttempt_ = oneBasedAttempt;
        persistent_ = persistent;
        thread_.Store<platform::MemoryOrder::Release>(platform::CurrentThreadId());
    }

    Allocator& inner_;
    platform::Atomic<uint64> thread_{0};
    uint64 attempts_ = 0;
    uint64 failureAttempt_ = 0;
    uint32 failedTag_ = 0;
    bool persistent_ = false;
};

// Thread 방식 원천 장면이다: 원천 장면에 잠금 파일 시스템과 원천만 쓰는 gate 처리기 표·nugget
// 캐시를 더한다. nugget 캐시는 backend IO를 캐시 잠금 밖에서 하므로 backend도 잠금 파일 시스템이다
// (22.4.2 2 nuggets). 셸 쪽 색인 갱신(Reindex)도 잠금 파일 시스템으로 한다.
struct ThreadScene {
    ThreadScene(AssetEnv& sceneEnv, const char* tag) noexcept
        : scene(sceneEnv, tag), files(sceneEnv.allocator, scene.project.files),
          processors(sceneEnv.allocator, sceneEnv.types, processor),
          nuggets(sceneEnv.allocator, files, scene.clock) {
    }

    // Thread 방식 설정이다(files·processors·nuggets는 원천 전용 — 22.4.2 2).
    EditorAssetSourceConfig Config() noexcept {
        return ConfigFor(EditorPrepareMode::Thread);
    }

    // 같은 원천 전용 자원으로 방식만 고른 설정이다(두 방식을 같은 장면으로 견주는 시험).
    EditorAssetSourceConfig ConfigFor(EditorPrepareMode mode) noexcept {
        EditorAssetSourceConfig config = scene.Config();
        config.files = &files;
        config.processors = &processors;
        config.nuggets = &nuggets;
        config.prepareMode = mode;
        return config;
    }

    // 셸 색인을 다시 만든다(Revision이 오른다).
    bool Reindex() noexcept {
        return static_cast<bool>(scene.project.index.Rebuild(files, ProjectScene::ReadOptions()));
    }

    SourceScene scene;
    asset_database_test::LockedFileSystem files;
    GatedProcessor processor;
    CookProcessorTable processors;
    NuggetCache nuggets;
};

// 일 하나를 거두기까지 돈다: 넘긴 일의 완료를 기다리고 Tick으로 거둔다.
inline bool HarvestThreadJob(EditorAssetSource& source) noexcept {
    EditorAssetSourceTestAccess::WaitPrepared(source);
    return static_cast<bool>(source.Tick());
}

// Begin → Tick(넘기기) → 완료 대기 → Tick(거두기)이다(실패하면 빈 handle).
inline AssetPrepareHandle CookOnThread(DeliverRig& rig, uint64 id) noexcept {
    auto begun = rig.client->Begin(FixedId(id), LoadPriority::Normal);
    if (!begun || !rig.source->Tick() || !HarvestThreadJob(*rig.source)) {
        return AssetPrepareHandle{};
    }

    return begun.Value();
}

// OnPrepared에서 원천 집합으로 Base를 열어 두고 그 스레드의 할당을 모두 실패시킨다(뒤이은 닫기가
// 실패한다 — 준비 스레드 쪽 고장).
class BreakingListener final : public EditorAssetSourceListener {
public:
    explicit BreakingListener(ThreadFailAllocator& failing) noexcept : failing_(failing) {
    }

    void OnPrepared(const CookArtifactRequest& request) noexcept override {
        opened = static_cast<bool>(request.editorPackages->Open(FixedId(BaseId)));
        ++prepared;
        failing_.FailFromAttempt(1);
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
    }

    bool opened = false;
    uint32 prepared = 0;

private:
    ThreadFailAllocator& failing_;
};

inline EditorAssetSourceStats ThreadStats(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

} // namespace rocks::editor_source_test
