#include "ManagerTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <Base/InitializerList.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// AssetManager::AddEntries 시험이다(Docs/Design/AssetSystem 22.4절 1 — AS5a): 로더 표와
// AssetManager 표를 한 묶음으로 늘려 덧붙인 항목을 요청·상주·조회하고, 상주 칸 Busy·Discard 뒤
// 덮기, 빈 칸 요청·같은 id 다시 더하기(두 표 크기 그대로), 할당 실패 주입(두 표 모두 그대로), 문맥
// 오류, Loader()로 직접 바꾼 표 불일치 Fatal을 본다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace manager_entry_tests_file {

using namespace rocks::asset_test;

namespace {

// scene 매니페스트에서 ids 항목만 담은 매니페스트를 out에 만든다(ids 오름차순).
bool ManagerPartialManifest(LoaderScene& scene, std::initializer_list<uint64> ids,
                            CookedManifest& out) noexcept {
    FillManifestHeader(out);
    for (uint64 id : ids) {
        auto added = out.entries.TryEmplaceBack(out.entries.GetAllocator());
        if (!added || !CopyCookedManifestEntry(scene.EntryOf(id), *added.Value())) {
            return false;
        }
    }

    return ValidateCookedManifest(out, out.entries.GetAllocator()).IsOk();
}

bool ManagerEntryCopies(LoaderScene& scene, std::initializer_list<uint64> ids,
                        Array<CookedManifestEntry>& out, uint8 changedKey = 0) noexcept {
    for (uint64 id : ids) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        if (!added || !CopyCookedManifestEntry(scene.EntryOf(id), *added.Value())) {
            return false;
        }

        if (changedKey != 0) {
            added.Value()->cookKey = ManifestDigestOf(changedKey);
        }
    }

    return true;
}

// AssetManager 묶음: 장면 전체를 IO에 올리고 initial 항목만으로 시작한다.
struct ManagerEntryRig {
    explicit ManagerEntryRig(AssetEnv& env) noexcept : rig(env), initial(env.allocator) {
    }

    bool Start(std::initializer_list<uint64> ids) noexcept {
        if (!rig.Cook() || !ManagerPartialManifest(rig.scene, ids, initial)) {
            return false;
        }

        rig.config.loader.manifest = &initial;
        if (allocator != nullptr) {
            rig.config.loader.allocator = allocator;
        }

        return rig.Start();
    }

    Result<void> Add(std::initializer_list<uint64> ids, uint8 changedKey = 0,
                     Span<const AssetId> remove = {}) noexcept {
        Array<CookedManifestEntry> entries(rig.env.allocator);
        if (!ManagerEntryCopies(rig.scene, ids, entries, changedKey)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return rig.manager->AddEntries(entries.View(), remove);
    }

    // id를 요청해 상주시키고 lease를 ready에 쥔다.
    bool Load(uint64 id, ReadyRecord& ready) noexcept {
        LoadTicket ticket = rig.Request(id);
        if (!ticket.IsValid() ||
            !rig.manager->OnReady(ticket, TaskLane::Game, RecordReady(rig.env.allocator, ready))) {
            return false;
        }

        return rig.Settle() && ready.error == ErrorCode::None && !ready.leases.IsEmpty();
    }

    ManagerRig rig;
    CookedManifest initial;
    Allocator* allocator = nullptr;
};

ErrorCode ManagerEntryErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

// 덧붙인 항목(Hard 의존 포함)을 AssetManager로 요청해 상주시키고, 경로·타입 조회와 상태 표에
// 나온다.
TEST(AssetManagerEntries_AddedEntriesLoad) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerEntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(2, 3);
    REQUIRE(entries.Start({1}));
    CHECK(entries.rig.manager->RequestAsset(RequestOf(2)).Error() == ErrorCode::NotFound);

    REQUIRE(entries.Add({2, 3}));
    CHECK(entries.rig.manager->Loader().EntryCount() == 3);
    CHECK(entries.rig.manager->FindByPath("/Game/P3").Value() == FixedId(3));
    CHECK(entries.rig.manager->AssetType(FixedId(2)).Value() == TestAssetType());
    ReadyRecord ready(env.allocator);
    REQUIRE(entries.Load(2, ready));
    CHECK(entries.rig.IsLoaded(3));
    CHECK(entries.rig.UnitOf(2).found);
    auto lease = entries.rig.manager->AcquireResidentLease(FixedId(3));
    CHECK(lease.IsOk());
}

// 경로는 표에 있는 동안 id로 찾는다(FindByPath의 반대).
TEST(AssetManagerEntries_PathOf) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerEntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.Start({1}));
    AssetManager& manager = *entries.rig.manager;
    auto first = manager.PathOf(FixedId(1));
    CHECK(first && first.Value() == "/Game/P1");
    CHECK(manager.PathOf(FixedId(2)).Error() == ErrorCode::NotFound);
    REQUIRE(entries.Add({2}));
    auto second = manager.PathOf(FixedId(2));
    CHECK(second && second.Value() == "/Game/P2");
    const AssetId removed[] = {FixedId(2)};
    REQUIRE(manager.AddEntries({}, Span<const AssetId>(removed)));
    CHECK(manager.PathOf(FixedId(2)).Error() == ErrorCode::NotFound);
    CHECK(manager.PathOf(AssetId{}).Error() == ErrorCode::NotFound);

    struct Call {
        const AssetManager* manager = nullptr;
        ErrorCode error = ErrorCode::None;
    } call{&manager};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Call*>(context);
                    state.error = state.manager->PathOf(FixedId(1)).Error();
                },
                &call) == platform::ThreadStatus::Success);
    (void)thread.Join();
    CHECK(call.error == ErrorCode::WrongThread);
    REQUIRE(manager.Shutdown());
    CHECK(manager.PathOf(FixedId(1)).Error() == ErrorCode::ShuttingDown);
}

// 상주 칸을 덮거나 빼면 Busy이고 두 표는 그대로다. Discard 뒤에는 같은 칸을 덮고 새 항목으로 다시
// 로드한다.
TEST(AssetManagerEntries_ReplaceAfterDiscard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerEntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.Start({1, 2}));
    ReadyRecord ready(env.allocator);
    REQUIRE(entries.Load(1, ready));

    CHECK(ManagerEntryErrorOf(entries.Add({1}, 30)) == ErrorCode::Busy);
    const AssetId one[] = {FixedId(1)};
    CHECK(ManagerEntryErrorOf(entries.rig.manager->AddEntries({}, Span<const AssetId>(one))) ==
          ErrorCode::Busy);
    // 같은 항목은 상주 중이어도 무동작이다.
    CHECK(entries.Add({1}));

    ready.leases.Clear();
    REQUIRE(entries.rig.Pump());
    REQUIRE(!entries.rig.IsLoaded(1));
    REQUIRE(entries.Add({1}, 30));
    CHECK(entries.rig.manager->Loader().FindEntryIndex(FixedId(1)) == 0);
    CHECK(entries.rig.manager->Loader().EntryAt(0)->cookKey == ManifestDigestOf(30));
    ReadyRecord again(env.allocator);
    REQUIRE(entries.Load(1, again));

    // 상주하지 않는 칸은 뺄 수 있고, 뺀 id 요청은 NotFound다.
    const AssetId two[] = {FixedId(2)};
    REQUIRE(entries.rig.manager->AddEntries({}, Span<const AssetId>(two)));
    CHECK(entries.rig.manager->RequestAsset(RequestOf(2)).Error() == ErrorCode::NotFound);
    CHECK(entries.rig.manager->FindByPath("/Game/P2").Error() == ErrorCode::NotFound);
    CHECK(entries.rig.manager->Loader().EntryCount() == 2);

    // 같은 id를 다시 더하면 빈 칸을 쓰고 두 표 크기는 그대로다(요청·상주가 그 칸으로 된다).
    REQUIRE(entries.Add({2}));
    CHECK(entries.rig.manager->Loader().EntryCount() == 2);
    CHECK(entries.rig.manager->Loader().FindEntryIndex(FixedId(2)) == 1);
    ReadyRecord reused(env.allocator);
    CHECK(entries.Load(2, reused));
    CHECK(entries.rig.manager->AcquireResidentLease(FixedId(2)).IsOk());
}

// 할당 실패 주입: AssetManager 표 용량과 로더 준비의 어느 할당이 실패해도 그 오류이고 두 표는
// 그대로다(다음 시도가 된다).
TEST(AssetManagerEntries_AllocationFailureLeavesTables) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    ManagerEntryRig entries(env);
    for (uint64 id = 1; id <= 12; ++id) {
        entries.rig.scene.Add(id);
    }

    entries.rig.scene.Hard(2, 3);
    entries.allocator = &failing;
    REQUIRE(entries.Start({1}));

    // 항목이 여럿이라 AssetManager 표 용량도 새로 잡는다(그 할당도 실패 주입에 든다).
    Array<CookedManifestEntry> add(env.allocator);
    REQUIRE(ManagerEntryCopies(entries.rig.scene, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, add));
    bool succeeded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt <= 300 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        AssetDiagnostic diagnostic;
        auto added = entries.rig.manager->AddEntries(add.View(), {}, &diagnostic);
        failing.DisableFailure();
        if (added) {
            succeeded = true;
            continue;
        }

        ++failures;
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(diagnostic.error == ErrorCode::OutOfMemory);
        CHECK(entries.rig.manager->Loader().EntryCount() == 1);
        CHECK(entries.rig.manager->FindByPath("/Game/P2").Error() == ErrorCode::NotFound);
    }

    CHECK(succeeded);
    CHECK(failures > 0);
    ReadyRecord ready(env.allocator);
    CHECK(entries.Load(2, ready));
}

// 문맥 오류: 시작 전 InvalidArgument, 다른 스레드 WrongThread, 준비 callback 안 WrongContext,
// Shutdown 뒤 ShuttingDown.
TEST(AssetManagerEntries_ContextErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerEntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.rig.Cook());
    REQUIRE(ManagerPartialManifest(entries.rig.scene, {1}, entries.initial));
    entries.rig.config.loader.manifest = &entries.initial;
    Array<CookedManifestEntry> two(env.allocator);
    REQUIRE(ManagerEntryCopies(entries.rig.scene, {2}, two));
    {
        AssetManager unstarted(entries.rig.config);
        AssetDiagnostic diagnostic;
        CHECK(unstarted.AddEntries(two.View(), {}, &diagnostic).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(diagnostic.error == ErrorCode::InvalidArgument);
    }

    REQUIRE(entries.rig.Start());
    ErrorCode inCallback = ErrorCode::None;
    LoadTicket ticket = entries.rig.Request(1);
    REQUIRE(ticket.IsValid());
    auto callback = AssetReadyCallback::TryCreate(
        env.allocator, [&](Result<AssetLease>, const AssetDiagnostic&) noexcept {
            auto added = entries.rig.manager->AddEntries(two.View(), {});
            inCallback = added ? ErrorCode::None : added.Error();
        });
    REQUIRE(callback);
    REQUIRE(entries.rig.manager->OnReady(ticket, TaskLane::Game, Move(callback.Value())));
    REQUIRE(entries.rig.Settle());
    CHECK(inCallback == ErrorCode::WrongContext);

    struct OffThread {
        AssetManager* manager = nullptr;
        Span<const CookedManifestEntry> add;
        ErrorCode error = ErrorCode::None;
    } off{entries.rig.manager.Get(), two.View()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<OffThread*>(context);
                    auto added = state.manager->AddEntries(state.add, {});
                    state.error = added ? ErrorCode::None : added.Error();
                },
                &off) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(off.error == ErrorCode::WrongThread);
    CHECK(entries.rig.manager->Loader().EntryCount() == 1);

    ticket = LoadTicket();
    REQUIRE(entries.rig.manager->Shutdown());
    CHECK(entries.rig.manager->AddEntries(two.View(), {}).Error() == ErrorCode::ShuttingDown);
}

namespace {

// 자식 프로세스 probe다(22.4절 1): Loader()로 로더 표만 늘리면 다음 Pump·AddEntries가 표 크기
// 불일치로 Fatal이다(경계 밖 접근 전에, AddEntries가 크기를 맞춰 위반을 감추기 전에). 돌아오면
// 검출이 빠졌다는 뜻이라 0을 돌려준다.
int ManagerEntryFatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    constexpr int ScenarioArgument = 3;
    if (argc <= ScenarioArgument) {
        return 5;
    }

    AssetEnv env;
    if (!env.Ready()) {
        return 2;
    }

    ManagerEntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    if (!entries.Start({1})) {
        return 3;
    }

    Array<CookedManifestEntry> two(env.allocator);
    if (!ManagerEntryCopies(entries.rig.scene, {2}, two)) {
        return 4;
    }

    if (!entries.rig.manager->Loader().PrepareAddEntries(two.View(), {})) {
        return 6;
    }

    entries.rig.manager->Loader().CommitAddEntries();
    if (StringView(argv[ScenarioArgument]) == StringView("add-entries")) {
        (void)entries.rig.manager->AddEntries({}, {});
    } else {
        (void)entries.rig.manager->Pump(AssetManagerPumpBudget{});
    }

    return 0;
}

const bool ManagerEntryProbeRegistered =
    rocks::test::RegisterProcessProbe("asset-manager-entries", &ManagerEntryFatalProbe);

bool ManagerEntryProbeFails(const char* scenario, const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {
        {"--process-probe", 15}, {"asset-manager-entries", 21}, {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 3;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    static char error[4096];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return false;
    }

    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    const bool abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return abnormal && strstr(error, message) != nullptr;
}

} // namespace

// AssetManager를 거치지 않고 Loader()로 항목을 바꾸면 AssetManager 진입점(Pump·AddEntries)이
// Fatal이다(죽음 시험).
TEST(AssetManagerEntries_LoaderDirectChangeIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ManagerEntryProbeRegistered);
    constexpr const char* OutOfSync =
        "AssetManager entry table is out of sync with its AssetLoader";
    CHECK(ManagerEntryProbeFails("pump", OutOfSync));
    CHECK(ManagerEntryProbeFails("add-entries", OutOfSync));
}

} // namespace manager_entry_tests_file
