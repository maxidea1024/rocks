#include "EditorAssetSourceThreadSupport.h"

#include <Core/FileError.h>
#include <TestSupport/Test.h>

// 에디터 원천 준비 스레드 시작 실패 시험이다(Docs/Design/AssetSystem 22.4.2 3·9 AS5f3c): launcher
// 실패 주입(시작 안 함 InvalidArgument·SystemError·Success, 시작하고 SystemError), 준비 스레드 단계
// 할당 실패, Game 쪽 할당 실패(스냅숏·기록 단계), Game 단계 기록 IO 실패. 모두 원천은 초기화되지
// 않고 루트 잠금을 놓으며, 다시 Initialize 하면 된다. 같은 launcher 겨눔으로 첫 일의 준비 스레드
// 쿠킹 할당 실패도 본다.
namespace rocks::test::editor_asset_source_thread_start_tests_file {

using namespace rocks::editor_source_test;

// 준비 스레드 단계 할당 실패 지점을 도는 상한이다(넘으면 시험 실패).
constexpr uint64 StartFailureAttemptLimit = 100000;
// Registry가 실패를 삼키는 유일한 할당(GC 참조 칸 표)의 tag다('GCRT' — ObjectRegistryGcInternal.h
// GcReferenceTableTag, AssetDatabase 시험 EditorPackageSetTestSupport.h와 같은 값).
constexpr uint32 GcReferenceTableTag = 0x47435254u;

// 시험 launcher의 동작이다.
enum class LaunchFault : uint8 {
    // 시작하지 않고 그 상태를 돌려준다.
    RefuseInvalid,
    RefuseSystem,
    // 시작하지 않고 Success를 돌려준다(계약 위반 — join할 스레드가 없다).
    SkipSuccess,
    // 시작하고 SystemError를 돌려준다(계약 위반 — 원천 상태 파괴가 join한다).
    StartThenSystem
};

struct LaunchFaultContext {
    LaunchFault fault = LaunchFault::RefuseInvalid;
    uint32 calls = 0;
};

platform::ThreadStatus LaunchWithFault(void* raw, platform::Thread& thread,
                                       platform::Thread::Entry entry, void* argument,
                                       const platform::ThreadOptions& options) noexcept {
    LaunchFaultContext& context = *static_cast<LaunchFaultContext*>(raw);
    ++context.calls;
    switch (context.fault) {
    case LaunchFault::RefuseInvalid:
        return platform::ThreadStatus::InvalidArgument;
    case LaunchFault::RefuseSystem:
        return platform::ThreadStatus::SystemError;
    case LaunchFault::SkipSuccess:
        return platform::ThreadStatus::Success;
    case LaunchFault::StartThenSystem:
        if (thread.Start(entry, argument, options) != platform::ThreadStatus::Success) {
            return platform::ThreadStatus::InvalidArgument;
        }

        return platform::ThreadStatus::SystemError;
    }

    return platform::ThreadStatus::InvalidArgument;
}

// 준비 스레드의 할당 실패를 겨누는 launcher 문맥이다: 새 스레드에서 allocator를 그 스레드로 겨눈 뒤
// 원래 entry를 부른다.
struct ArmedLaunchContext {
    ThreadFailAllocator* failing = nullptr;
    uint64 attempt = 0;
    platform::Thread::Entry entry = nullptr;
    void* argument = nullptr;
};

void RunArmedPrepareThread(void* raw) noexcept {
    ArmedLaunchContext& context = *static_cast<ArmedLaunchContext*>(raw);
    context.failing->FailOnAttempt(context.attempt);
    context.entry(context.argument);
}

platform::ThreadStatus LaunchArmed(void* raw, platform::Thread& thread,
                                   platform::Thread::Entry entry, void* argument,
                                   const platform::ThreadOptions& options) noexcept {
    ArmedLaunchContext& context = *static_cast<ArmedLaunchContext*>(raw);
    context.entry = entry;
    context.argument = argument;
    return thread.Start(RunArmedPrepareThread, &context, options);
}

// launcher 실패: 시작하지 않은 InvalidArgument는 InvalidArgument, 그 밖(SystemError·시작하지 않은
// Success·시작한 뒤 SystemError)은 OutOfMemory다. 모두 초기화되지 않고 잠금을 놓으며, launcher 없이
// 다시 Initialize하면 된다.
TEST(EditorAssetSource_ThreadLauncherFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-launch");
    REQUIRE(thread.scene.ready);
    struct Expectation {
        LaunchFault fault;
        ErrorCode error;
    };

    const Expectation expectations[] = {
        {LaunchFault::RefuseInvalid, ErrorCode::InvalidArgument},
        {LaunchFault::RefuseSystem, ErrorCode::OutOfMemory},
        {LaunchFault::SkipSuccess, ErrorCode::OutOfMemory},
        {LaunchFault::StartThenSystem, ErrorCode::OutOfMemory},
    };
    for (const Expectation& expectation : expectations) {
        LaunchFaultContext context;
        context.fault = expectation.fault;
        EditorAssetSourceConfig config = thread.Config();
        config.launch = LaunchWithFault;
        config.launchContext = &context;
        EditorAssetSource source;
        const Result<void> initialized = source.Initialize(config);
        CHECK(!initialized && initialized.Error() == expectation.error);
        CHECK(context.calls == 1);
        CHECK(!source.IsInitialized());
        CHECK(thread.scene.SourceLockFree());
    }

    EditorAssetSource source;
    REQUIRE(source.Initialize(thread.Config()));
    CHECK(ThreadStats(source).snapshotCopies == 1);
}

// 준비 스레드 단계(원천 패키지 집합·원천 머리) 할당 실패: 실패 지점마다 Initialize가
// OutOfMemory이고 초기화되지 않으며 잠금을 놓는다. 지점을 지나면 성공한다(Game 쪽 할당은 세지
// 않는다).
TEST(EditorAssetSource_ThreadStartupAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-startup-oom");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ArmedLaunchContext context;
        context.failing = &failing;
        context.attempt = attempt;
        EditorAssetSourceConfig config = thread.Config();
        config.allocator = &failing;
        config.launch = LaunchArmed;
        config.launchContext = &context;
        bool succeeded = false;
        {
            EditorAssetSource source;
            const Result<void> initialized = source.Initialize(config);
            succeeded = static_cast<bool>(initialized);
            if (!succeeded) {
                CHECK(initialized.Error() == ErrorCode::OutOfMemory);
                CHECK(!source.IsInitialized());
            }
        }

        // 원천 파괴가 준비 스레드를 join했다 — 이제 겨눔을 푼다.
        failing.DisableFailure();
        CHECK(thread.scene.SourceLockFree());
        if (succeeded) {
            break;
        }

        ++failures;
        REQUIRE(attempt < StartFailureAttemptLimit);
    }

    CHECK(failures > 0);
}

// 준비 스레드 쿠킹 할당 실패: 같은 겨눔으로 시작 단계를 지난 지점은 첫 일(Leaf — 패키지 하나)의
// 쿠킹(대상 id 복사 포함)에 떨어진다. 일 안에서 실패가 났으면 거두는 Tick이 OutOfMemory이거나 그
// 기록이 OutOfMemory로 Failed다. 예외는 Registry가 계약으로 삼키는 GC 참조 표 할당(tag GCRT —
// 실패하면 trace로 대신, EditorPackageSet_AllocationFailures와 같다)이고 그 실패만 Ready다. 실패가
// 일에 닿지 않는 지점이 되면 Ready이고 끝난다.
TEST(EditorAssetSource_ThreadCookAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-cook-oom");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    uint32 startFailures = 0;
    uint32 cookFailures = 0;
    uint32 toleratedFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ArmedLaunchContext context;
        context.failing = &failing;
        context.attempt = attempt;
        EditorAssetSourceConfig config = thread.Config();
        config.allocator = &failing;
        config.launch = LaunchArmed;
        config.launchContext = &context;
        bool reached = false;
        {
            DeliverRig rig(thread.scene);
            if (!rig.Open(config)) {
                ++startFailures;
            } else {
                auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
                REQUIRE(leaf);
                REQUIRE(rig.source->Tick());
                EditorAssetSourceTestAccess::WaitPrepared(*rig.source);
                const bool fired = failing.Fired();
                const bool tolerated = fired && failing.FailedTag() == GcReferenceTableTag;
                const Result<void> harvested = rig.source->Tick();
                if (!harvested) {
                    CHECK(fired && !tolerated && harvested.Error() == ErrorCode::OutOfMemory);
                } else {
                    TestSink sink(env.allocator);
                    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
                    const AssetPrepareStatus status = rig.client->Status(leaf.Value());
                    if (fired && !tolerated) {
                        CHECK(status.state == AssetPrepareState::Failed &&
                              status.error == ErrorCode::OutOfMemory);
                    } else {
                        CHECK(status.state == AssetPrepareState::Ready);
                    }
                }

                reached = !fired;
                if (tolerated) {
                    ++toleratedFailures;
                } else if (fired) {
                    ++cookFailures;
                }

                rig.client->Release(leaf.Value());
            }
        }

        // 원천 파괴가 준비 스레드를 join했다 — 이제 겨눔을 푼다.
        failing.DisableFailure();
        CHECK(thread.scene.SourceLockFree());
        if (reached) {
            break;
        }

        REQUIRE(attempt < StartFailureAttemptLimit);
    }

    CHECK(startFailures > 0 && cookFailures > 0 && toleratedFailures > 0);
}

// Game 쪽 할당 실패(Thread): 스냅숏 만들기·복사(스레드 시작 전)와 스레드 시작 뒤 기록 읽기·거르기·
// 정리 단계의 실패 지점마다 Initialize가 OutOfMemory이고 초기화되지 않으며 잠금을 놓는다(준비
// 스레드는 원천 상태 파괴가 join — 그 스레드의 할당은 세지 않는다). 지나면 기록을 그대로 읽는다.
TEST(EditorAssetSource_ThreadGameAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-game-oom");
    REQUIRE(thread.scene.ready);
    usize recorded = 0;
    {
        DeliverRig rig(thread.scene);
        REQUIRE(rig.Open(thread.Config()));
        const AssetPrepareHandle villain = CookOnThread(rig, VillainId);
        REQUIRE(villain.generation != 0);
        rig.client->Release(villain);
        recorded = rig.source->Record().entries.Size();
    }

    REQUIRE(recorded > 0);
    Array<uint8> record(env.allocator);
    REQUIRE(record.TryAppend(thread.scene.project.files.Bytes(SourceRecord)));
    ThreadFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(thread.scene.WriteRecord(record.View()));
        EditorAssetSourceConfig config = thread.Config();
        config.allocator = &failing;
        bool succeeded = false;
        {
            EditorAssetSource source;
            failing.FailOnAttempt(attempt);
            const Result<void> initialized = source.Initialize(config);
            failing.DisableFailure();
            succeeded = static_cast<bool>(initialized);
            if (succeeded) {
                CHECK(source.Record().entries.Size() == recorded);
            } else {
                CHECK(initialized.Error() == ErrorCode::OutOfMemory);
                CHECK(!source.IsInitialized());
            }
        }

        CHECK(thread.scene.SourceLockFree());
        if (succeeded) {
            break;
        }

        ++failures;
        REQUIRE(attempt < StartFailureAttemptLimit);
    }

    CHECK(failures > 0);
}

// Game 단계 기록 읽기 IO 실패: 준비 스레드가 시작 단계를 마친 뒤 기록 읽기가 실패하면 그 오류이고
// 초기화되지 않으며 잠금을 놓는다(준비 스레드는 원천 상태 파괴가 join). fault를 지우면 다시
// Initialize된다(4 byte 기록은 깨진 기록이라 빈 기록으로 시작).
TEST(EditorAssetSource_ThreadRecordReadFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-record-io");
    REQUIRE(thread.scene.ready);
    const uint8 bytes[] = {1, 2, 3, 4};
    REQUIRE(thread.scene.WriteRecord(bytes, MemoryFault::Read));
    {
        EditorAssetSource source;
        const Result<void> failed = source.Initialize(thread.Config());
        CHECK(!failed && failed.Error() == FileErrorCode(asset_database_test::MemoryError));
        CHECK(!source.IsInitialized());
    }

    CHECK(thread.scene.SourceLockFree());
    REQUIRE(thread.scene.WriteRecord(bytes));
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(thread.Config()));
    CHECK(logs.Count(LogLevel::Warning, "is corrupt") == 1);
    CHECK(source.Record().entries.IsEmpty());
}

} // namespace rocks::test::editor_asset_source_thread_start_tests_file
