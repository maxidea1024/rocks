#include "ManagerTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <initializer_list>
#include <string.h>

// AssetManager 패키지 준비 시험이다(Docs/Design/AssetSystem 22.4절 2 — AS5b): 손으로 돌리는
// 준비자(TestPreparer)로 준비 뒤 로드·준비 안 하는 대상(상주·진행 중)·준비 실패 진단과 Error 로그·
// 취소(토큰·티켓·scope·Shutdown)·겹치는 폐포·동기 오류·Ready 뒤 동기 NotFound·LoadBlocking
// (CookAndDeliver·Draining 미룸·진전 없음 Fatal·대기 계수)·조회 순서·PrimaryAsset·RunWhenReady 표
// 밖 id·준비자 Pump 문맥과 오류·handle마다 판정·Discarding 중 재요청·할당 실패를 본다. 순서는 모두
// 시험이 정한다(시간·경쟁에 기대지 않는다).
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace manager_prepare_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint32 PrepMaxRecords = 16;
constexpr uint32 PrepMaxHandles = 32;
constexpr uint32 PrepMaxClosure = 8;
constexpr uint32 PrepMaxKnown = 16;
constexpr uint32 PrepMaxMembers = 4;

// 준비 기록 하나다(폐포 = 뿌리와 Hard·bundle 구성원).
struct PrepRecord {
    bool used = false;
    uint64 closure[PrepMaxClosure] = {};
    uint32 closureCount = 0;
    bool cooked = false;
    bool delivered = false;
    uint32 handles = 0;
};

struct PrepHandle {
    bool used = false;
    uint32 generation = 0;
    uint32 record = 0;
    uint64 asset = 0;
    AssetPrepareStatus status;
};

struct PrepBundle {
    const char* name = "";
    uint64 members[PrepMaxMembers] = {};
    uint32 count = 0;
};

// 손으로 돌리는 준비자다: 시험이 Cook·Fail로 기록을 끝내고, Pump가 끝난 기록의 항목을 sink로
// 넘긴다(Draining이면 그 기록 전체를 미룬다, Held·같은 항목은 뺀다, busyMember는 경로 충돌로 뺀
// 것처럼 그 handle만 Busy). 항목은 장면 매니페스트에서 복사한다(changedKey면 cookKey를 바꾼다).
class TestPreparer final : public AssetPackagePreparer {
public:
    Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority priority) noexcept override {
        ++begins;
        lastPriority = priority;
        const uint64 id = IdOf(asset);
        if (id == 0) {
            return Result<AssetPrepareHandle>::Failure(ErrorCode::NotFound);
        }

        if (id == editorOnly) {
            return Result<AssetPrepareHandle>::Failure(ErrorCode::InvalidArgument);
        }

        // 아직 쿠킹하지 않은 기록의 폐포에 들면 붙는다.
        uint32 record = PrepMaxRecords;
        for (uint32 index = 0; index < PrepMaxRecords; ++index) {
            if (records[index].used && !records[index].cooked && Contains(records[index], id)) {
                record = index;
                break;
            }
        }

        if (record == PrepMaxRecords) {
            for (uint32 index = 0; index < PrepMaxRecords && record == PrepMaxRecords; ++index) {
                if (!records[index].used) {
                    record = index;
                }
            }

            if (record == PrepMaxRecords) {
                return Result<AssetPrepareHandle>::Failure(ErrorCode::CapacityExceeded);
            }

            records[record] = PrepRecord{};
            records[record].used = true;
            records[record].cooked = autoCook;
            AddClosure(records[record], id);
            ++recordsMade;
        }

        for (uint32 index = 0; index < PrepMaxHandles; ++index) {
            PrepHandle& handle = handles[index];
            if (handle.used) {
                continue;
            }

            handle.used = true;
            ++handle.generation;
            handle.record = record;
            handle.asset = id;
            handle.status = AssetPrepareStatus{};
            ++records[record].handles;
            ++live;
            return Result<AssetPrepareHandle>::Success(
                AssetPrepareHandle{index, handle.generation});
        }

        return Result<AssetPrepareHandle>::Failure(ErrorCode::CapacityExceeded);
    }

    AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept override {
        if (!Valid(handle)) {
            ++contractViolations;
            AssetPrepareStatus status;
            status.state = AssetPrepareState::Failed;
            status.error = ErrorCode::StaleHandle;
            return status;
        }

        return handles[handle.index].status;
    }

    void Release(AssetPrepareHandle handle) noexcept override {
        if (!Valid(handle)) {
            ++contractViolations;
            return;
        }

        PrepHandle& slot = handles[handle.index];
        slot.used = false;
        PrepRecord& record = records[slot.record];
        if (--record.handles == 0) {
            record.used = false;
        }

        ++releases;
        --live;
    }

    Result<void> Pump(AssetEntrySink& sink, AssetPrepareWork work) noexcept override {
        ++pumps;
        lastSink = &sink;
        if (onPump != nullptr) {
            onPump(onPumpContext, work);
        }

        if (work == AssetPrepareWork::CookAndDeliver) {
            ++cookPumps;
            for (PrepRecord& record : records) {
                if (record.used && !record.cooked && !stuck) {
                    if (failCook != ErrorCode::None) {
                        FailRecord(record, failCook, AssetDiagnosticCode::MissingDependency);
                    } else {
                        record.cooked = true;
                    }
                }
            }
        }

        for (uint32 index = 0; index < PrepMaxRecords; ++index) {
            PrepRecord& record = records[index];
            if (record.used && record.cooked && !record.delivered) {
                Deliver(index, sink);
            }
        }

        if (removeAfter != 0) {
            const AssetId removed[] = {FixedId(removeAfter)};
            removeAfter = 0;
            removeResult = sink.AddEntries({}, Span<const AssetId>(removed), nullptr).IsOk();
        }

        return pumpError == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(pumpError);
    }

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        for (uint32 index = 0; index < knownCount; ++index) {
            if (scene->EntryOf(known[index]).pathHint.View() == path) {
                return Result<AssetId>::Success(FixedId(known[index]));
            }
        }

        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        const uint64 id = IdOf(asset);
        if (id == 0) {
            return Result<TypeId>::Failure(ErrorCode::NotFound);
        }

        return Result<TypeId>::Success(scene->EntryOf(id).type);
    }

    Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept override {
        out.primary = false;
        out.bundles.Clear();
        const uint64 id = IdOf(asset);
        if (id == 0) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (id != primary) {
            return Result<void>::Success();
        }

        out.primary = true;
        for (uint32 index = 0; index < bundleCount; ++index) {
            auto added = out.bundles.TryEmplaceBack(out.bundles.GetAllocator());
            if (!added || !added.Value()->name.TryAssign(StringView(bundles[index].name))) {
                out.bundles.Clear();
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (uint32 member = 0; member < bundles[index].count; ++member) {
                if (!added.Value()->members.TryPushBack(FixedId(bundles[index].members[member]))) {
                    out.bundles.Clear();
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        return Result<void>::Success();
    }

    void Know(std::initializer_list<uint64> ids) noexcept {
        for (uint64 id : ids) {
            known[knownCount++] = id;
        }
    }

    // 색인에서 지운다(지운 에셋).
    void Forget(uint64 id) noexcept {
        for (uint32 index = 0; index < knownCount; ++index) {
            if (known[index] == id) {
                known[index] = known[--knownCount];
                return;
            }
        }
    }

    // id를 폐포에 담은 기록을 쿠킹 끝으로 표시한다(다음 Pump가 넘긴다).
    bool Cook(uint64 id) noexcept {
        for (PrepRecord& record : records) {
            if (record.used && !record.cooked && Contains(record, id)) {
                record.cooked = true;
                return true;
            }
        }

        return false;
    }

    // id를 폐포에 담은 기록을 실패로 끝낸다(붙은 handle 모두 Failed).
    bool Fail(uint64 id, ErrorCode error, AssetDiagnosticCode code) noexcept {
        for (PrepRecord& record : records) {
            if (record.used && !record.cooked && Contains(record, id)) {
                FailRecord(record, error, code);
                return true;
            }
        }

        return false;
    }

    LoaderScene* scene = nullptr;
    Allocator* allocator = nullptr;
    PrepRecord records[PrepMaxRecords];
    PrepHandle handles[PrepMaxHandles];
    uint64 known[PrepMaxKnown] = {};
    uint32 knownCount = 0;
    uint64 editorOnly = 0;
    uint64 primary = 0;
    PrepBundle bundles[2];
    uint32 bundleCount = 0;
    // 넘길 때 그 id handle만 경로 충돌로 뺀 것처럼 Busy로 Failed다(0 = 없음).
    uint64 busyMember = 0;
    // 0이 아니면 넘기는 항목의 cookKey를 이 값으로 바꾼다(디스크에서 바뀐 에셋).
    uint8 changedKey = 0;
    // Begin한 기록을 곧바로 쿠킹 끝으로 둔다.
    bool autoCook = false;
    // CookAndDeliver도 쿠킹하지 않는다(진전 없음 Fatal 시험).
    bool stuck = false;
    // CookAndDeliver의 쿠킹이 이 오류로 실패한다.
    ErrorCode failCook = ErrorCode::None;
    // Pump가 이 오류를 돌려준다(넘기기는 한다).
    ErrorCode pumpError = ErrorCode::None;
    // 0이 아니면 다음 Pump 끝에 이 id를 sink로 뺀다(경로 충돌 전이).
    uint64 removeAfter = 0;
    bool removeResult = false;
    // 마지막 Pump의 sink다(밖에서 쓰면 Fatal인지 보는 죽음 시험).
    AssetEntrySink* lastSink = nullptr;
    void (*onPump)(void* context, AssetPrepareWork work) noexcept = nullptr;
    void* onPumpContext = nullptr;
    LoadPriority lastPriority = LoadPriority::Normal;
    uint32 begins = 0;
    uint32 releases = 0;
    uint32 recordsMade = 0;
    uint32 pumps = 0;
    uint32 cookPumps = 0;
    uint32 deferrals = 0;
    uint32 pathKeyHits = 0;
    uint32 pathKeyMisses = 0;
    uint32 live = 0;
    mutable uint32 contractViolations = 0;

private:
    uint64 IdOf(AssetId asset) const noexcept {
        for (uint32 index = 0; index < knownCount; ++index) {
            if (FixedId(known[index]) == asset) {
                return known[index];
            }
        }

        return 0;
    }

    bool Valid(AssetPrepareHandle handle) const noexcept {
        return handle.index < PrepMaxHandles && handles[handle.index].used &&
               handles[handle.index].generation == handle.generation;
    }

    static bool Contains(const PrepRecord& record, uint64 id) noexcept {
        for (uint32 index = 0; index < record.closureCount; ++index) {
            if (record.closure[index] == id) {
                return true;
            }
        }

        return false;
    }

    void AddClosure(PrepRecord& record, uint64 id) noexcept {
        if (Contains(record, id)) {
            return;
        }

        record.closure[record.closureCount++] = id;
        const LoaderNode* node = scene->Find(id);
        for (uint32 index = 0; index < node->hardCount; ++index) {
            AddClosure(record, node->hard[index]);
        }

        if (id == primary) {
            for (uint32 bundle = 0; bundle < bundleCount; ++bundle) {
                for (uint32 member = 0; member < bundles[bundle].count; ++member) {
                    AddClosure(record, bundles[bundle].members[member]);
                }
            }
        }
    }

    void SetHandles(uint32 record, ErrorCode error, const AssetDiagnostic& diagnostic) noexcept {
        for (PrepHandle& handle : handles) {
            if (!handle.used || handle.record != record) {
                continue;
            }

            if (error != ErrorCode::None) {
                handle.status.state = AssetPrepareState::Failed;
                handle.status.error = error;
                handle.status.diagnostic = diagnostic;
            } else if (handle.asset == busyMember) {
                handle.status.state = AssetPrepareState::Failed;
                handle.status.error = ErrorCode::Busy;
                handle.status.diagnostic = AssetDiagnostic{};
                handle.status.diagnostic.error = ErrorCode::Busy;
                handle.status.diagnostic.asset = FixedId(handle.asset);
            } else {
                handle.status.state = AssetPrepareState::Ready;
            }
        }
    }

    void FailRecord(PrepRecord& record, ErrorCode error, AssetDiagnosticCode code) noexcept {
        record.cooked = true;
        record.delivered = true;
        AssetDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.error = error;
        diagnostic.asset = FixedId(record.closure[0]);
        SetHandles(static_cast<uint32>(&record - records), error, diagnostic);
    }

    void Deliver(uint32 index, AssetEntrySink& sink) noexcept {
        PrepRecord& record = records[index];
        for (uint32 member = 0; member < record.closureCount; ++member) {
            if (sink.EntryReplaceState(FixedId(record.closure[member])) ==
                AssetEntryReplaceState::Draining) {
                ++deferrals;
                return;
            }
        }

        Array<CookedManifestEntry> add(*allocator);
        // 경로 키 조회(지운 에셋·옮긴 경로 찾기)가 표의 id를 준다.
        if (sink.FindEntryByPathKey("/game/nothing") == AssetId{}) {
            ++pathKeyMisses;
        }

        for (uint32 member = 0; member < record.closureCount; ++member) {
            const uint64 id = record.closure[member];
            const CookedManifestEntry* existing = sink.FindEntry(FixedId(id));
            if (existing != nullptr &&
                sink.FindEntryByPathKey(existing->pathHint.View()) == FixedId(id)) {
                ++pathKeyHits;
            }
            if (id == busyMember ||
                sink.EntryReplaceState(FixedId(id)) == AssetEntryReplaceState::Held) {
                continue;
            }

            auto added = add.TryEmplaceBack(*allocator);
            if (!added || !CopyCookedManifestEntry(scene->EntryOf(id), *added.Value())) {
                FailRecord(record, ErrorCode::OutOfMemory, AssetDiagnosticCode::None);
                return;
            }

            if (changedKey != 0) {
                added.Value()->cookKey = ManifestDigestOf(changedKey);
            }

            const CookedManifestEntry* current = sink.FindEntry(FixedId(id));
            if (current != nullptr && SameCookedManifestEntry(*current, *added.Value())) {
                (void)add.TryPopBack();
            }
        }

        AssetDiagnostic diagnostic;
        const Result<void> added =
            add.IsEmpty() ? Result<void>::Success() : sink.AddEntries(add.View(), {}, &diagnostic);
        record.delivered = true;
        SetHandles(index, added ? ErrorCode::None : added.Error(), diagnostic);
    }
};

// 준비자 시험 묶음이다. 소멸 순서: AssetManager(rig) → 매니페스트 → 준비자(AssetManager가 준비자를
// 빌린다 — 종료가 준비 handle을 놓는다).
struct PrepareRig {
    explicit PrepareRig(AssetEnv& env) noexcept : initial(env.allocator), rig(env) {
        preparer.scene = &rig.scene;
        preparer.allocator = &env.allocator;
    }

    bool Start(std::initializer_list<uint64> ids) noexcept {
        if (!rig.Cook()) {
            return false;
        }

        FillManifestHeader(initial);
        for (uint64 id : ids) {
            auto added = initial.entries.TryEmplaceBack(initial.entries.GetAllocator());
            if (!added || !CopyCookedManifestEntry(rig.scene.EntryOf(id), *added.Value())) {
                return false;
            }
        }

        if (!ValidateCookedManifest(initial, initial.entries.GetAllocator()).IsOk()) {
            return false;
        }

        rig.config.loader.manifest = &initial;
        rig.config.preparer = &preparer;
        if (allocator != nullptr) {
            rig.config.loader.allocator = allocator;
        }

        return rig.Start();
    }

    // 티켓을 내고 callback을 ready에 건다.
    LoadTicket Watch(uint64 id, ReadyRecord& ready, AssetScope* scope = nullptr) noexcept {
        LoadTicket ticket = rig.Request(id, scope);
        if (ticket.IsValid() &&
            !rig.manager->OnReady(ticket, TaskLane::Game, RecordReady(rig.env.allocator, ready))) {
            return LoadTicket();
        }

        return ticket;
    }

    // ready가 불릴 때까지 Settle을 되풀이한다(넘기기 미룸이 풀리는 데 한 바퀴 더 걸린다).
    bool SettleUntil(const ReadyRecord& ready, uint32 limit = 8) noexcept {
        for (uint32 round = 0; round < limit && ready.calls == 0; ++round) {
            if (!rig.Settle()) {
                return false;
            }
        }

        return ready.calls != 0;
    }

    AssetManagerSnapshot Snapshot() noexcept {
        AssetManagerSnapshot snapshot(rig.env.allocator);
        CHECK(rig.manager->Describe(snapshot));
        return snapshot;
    }

    const CookedManifestEntry* Entry(uint64 id) noexcept {
        AssetLoader& loader = rig.manager->Loader();
        return loader.EntryAt(loader.FindEntryIndex(FixedId(id)));
    }

    // id를 요청·로드한 뒤 티켓을 놓는다(lease는 ready가 쥔다).
    bool LoadResident(uint64 id, ReadyRecord& ready) noexcept {
        LoadTicket ticket = Watch(id, ready);
        return ticket.IsValid() && SettleUntil(ready) && ready.error == ErrorCode::None;
    }

    TestPreparer preparer;
    CookedManifest initial;
    ManagerRig rig;
    Allocator* allocator = nullptr;
};

// 버린 IO가 남은 칸(Draining)을 만든다: id를 준비 없이(같은 항목) 요청해 IO를 붙잡고 티켓을 놓는다.
bool PrepareDrainingSlot(PrepareRig& prepare, uint64 id) noexcept {
    prepare.preparer.autoCook = true;
    prepare.rig.io.hold = true;
    {
        LoadTicket ticket = prepare.rig.Request(id);
        if (!ticket.IsValid() || !prepare.rig.Pump()) {
            return false;
        }
    }

    if (!prepare.rig.Pump()) {
        return false;
    }

    return prepare.rig.manager->Loader().EntryReplaceState(FixedId(id)) ==
           AssetEntryReplaceState::Draining;
}

// Error 로그 문구를 모은다.
class PrepareLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 8;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct PrepareLogs {
    PrepareLogs() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, capture)) {
    }

    static LogSystem& Started(LogSystem& logs, PrepareLogCapture& capture) noexcept {
        {
            SystemAllocator resetAllocator;
            LogSystem reset(resetAllocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }

        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    bool AnyErrorHas(StringView first, StringView second) noexcept {
        (void)logs.Pump();
        for (uint32 index = 0; index < capture.count; ++index) {
            const StringView message(capture.messages[index]);
            if (message.Contains(first, StringComparison::CaseSensitive) &&
                message.Contains(second, StringComparison::CaseSensitive)) {
                return true;
            }
        }

        return false;
    }

    SystemAllocator allocator;
    PrepareLogCapture capture;
    LogSystem logs;
    LogInstallScope installed;
};

struct PrepareDeferred {
    uint32 runs = 0;
    uint32 fails = 0;
    ErrorCode error = ErrorCode::None;
};

DeferredRun PrepareRunOf(Allocator& allocator, PrepareDeferred& record) noexcept {
    auto made =
        DeferredRun::TryCreate(allocator, [&record](const AssetLease&) noexcept { ++record.runs; });
    return made ? Move(made.Value()) : DeferredRun();
}

DeferredFail PrepareFailOf(Allocator& allocator, PrepareDeferred& record) noexcept {
    auto made = DeferredFail::TryCreate(
        allocator, [&record](ErrorCode error, const AssetDiagnostic&) noexcept {
            ++record.fails;
            record.error = error;
        });
    return made ? Move(made.Value()) : DeferredFail();
}

struct PrimaryOutcome {
    explicit PrimaryOutcome(Allocator& allocator) noexcept : lease(allocator) {
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    usize assets = 0;
    PrimaryAssetLease lease;
};

PrimaryReadyCallback PrepareRecordPrimary(Allocator& allocator, PrimaryOutcome& outcome) noexcept {
    auto made = PrimaryReadyCallback::TryCreate(
        allocator, [&outcome](Result<PrimaryAssetLease> lease, const AssetDiagnostic&) noexcept {
            ++outcome.calls;
            outcome.error = lease ? ErrorCode::None : lease.Error();
            if (lease) {
                outcome.assets = lease.Value().Leases().Size();
                outcome.lease = Move(lease.Value());
            }
        });
    return made ? Move(made.Value()) : PrimaryReadyCallback();
}

// 장면 1, 2, 3(2 → 3 Hard)을 쿠킹하고 1만 표에 둔 채 시작한다(색인은 셋 모두).
bool StartChain(PrepareRig& prepare) noexcept {
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.rig.scene.Hard(2, 3);
    prepare.preparer.Know({1, 2, 3});
    return prepare.Start({1});
}

} // namespace

// 표에 없는 에셋을 요청하면 준비한다: 쿠킹 전에는 Preparing으로 남고(callback 없음), 쿠킹 뒤 Pump가
// 넘기고 로더에 요청해 Hard 대상과 함께 로드한다. callback은 한 번이고 준비 handle은 놓는다.
TEST(AssetManagerPrepare_PreparedThenLoads) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = prepare.Watch(2, ready);
    REQUIRE(ticket.IsValid());
    CHECK(prepare.preparer.begins == 1);
    CHECK(prepare.preparer.live == 1);
    CHECK(prepare.Snapshot().preparingTickets == 1);

    REQUIRE(prepare.rig.Settle());
    CHECK(ready.calls == 0);
    CHECK(prepare.Snapshot().preparingTickets == 1);

    REQUIRE(prepare.preparer.Cook(2));
    REQUIRE(prepare.SettleUntil(ready));
    CHECK(ready.calls == 1);
    CHECK(ready.error == ErrorCode::None);
    CHECK(prepare.rig.IsLoaded(2) && prepare.rig.IsLoaded(3));
    CHECK(prepare.rig.manager->Loader().EntryCount() == 3);
    CHECK(prepare.preparer.live == 0 && prepare.preparer.releases == 1);
    CHECK(prepare.Snapshot().preparingTickets == 0);
    REQUIRE(prepare.rig.Settle());
    CHECK(ready.calls == 1);
    CHECK(prepare.preparer.contractViolations == 0);
    CHECK(prepare.preparer.pathKeyMisses > 0);
}

// 상주·진행 중(Held) 대상은 준비하지 않는다(Begin 0회). 상주한 Hard 대상을 가진 새 에셋은 그
// 대상을 빼고(Held) 넘겨 상주한 것을 쓴다.
TEST(AssetManagerPrepare_ResidentAndInFlightSkipPrepare) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.rig.scene.Hard(2, 1);
    prepare.preparer.Know({1, 2, 3});
    prepare.preparer.autoCook = true;
    REQUIRE(prepare.Start({1}));

    // 표에 있지만 상주하지 않는 1도 준비한다(디스크가 바뀌었는지 원천이 판정한다).
    ReadyRecord one(env.allocator);
    REQUIRE(prepare.LoadResident(1, one));
    CHECK(prepare.preparer.begins == 1);
    ReadyRecord again(env.allocator);
    REQUIRE(prepare.LoadResident(1, again));
    CHECK(prepare.preparer.begins == 1);

    // 진행 중(IO 붙잡음)인 3의 두 번째 요청은 준비하지 않는다.
    prepare.rig.io.hold = true;
    ReadyRecord first(env.allocator);
    LoadTicket firstTicket = prepare.Watch(3, first);
    REQUIRE(firstTicket.IsValid());
    REQUIRE(prepare.rig.Pump());
    REQUIRE(prepare.rig.manager->Loader().EntryReplaceState(FixedId(3)) ==
            AssetEntryReplaceState::Held);
    CHECK(prepare.preparer.begins == 2);
    ReadyRecord second(env.allocator);
    LoadTicket secondTicket = prepare.Watch(3, second);
    REQUIRE(secondTicket.IsValid());
    CHECK(prepare.preparer.begins == 2);
    prepare.rig.io.hold = false;
    prepare.rig.io.Complete();
    REQUIRE(prepare.SettleUntil(second));
    CHECK(first.error == ErrorCode::None && second.error == ErrorCode::None);

    // 2 → 1(상주): 1은 Held라 빼고 2만 넘긴다.
    const uint32 hits = prepare.preparer.pathKeyHits;
    ReadyRecord two(env.allocator);
    REQUIRE(prepare.LoadResident(2, two));
    CHECK(prepare.preparer.begins == 3);
    CHECK(prepare.preparer.pathKeyHits > hits);
    CHECK(prepare.rig.UnitOf(1).found && prepare.rig.IsLoaded(2));
}

// 준비 실패: 티켓은 준비 진단으로 끝나고 Error 로그를 남긴다(준비 handle은 놓는다).
TEST(AssetManagerPrepare_FailureReportsDiagnostic) {
    PrepareLogs logs;
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = prepare.Watch(2, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(prepare.preparer.Fail(2, ErrorCode::CorruptData, AssetDiagnosticCode::TypeMismatch));
    REQUIRE(prepare.SettleUntil(ready));
    CHECK(ready.error == ErrorCode::CorruptData);
    CHECK(ready.diagnostic.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(ready.diagnostic.asset == FixedId(2));
    CHECK(logs.AnyErrorHas("Preparing asset", "CorruptData"));
    CHECK(prepare.preparer.live == 0);
    CHECK(!prepare.rig.IsLoaded(2));
}

// Preparing 티켓의 끝: 취소 토큰·티켓 소멸·scope Revoke·Shutdown 모두 준비 handle을 놓는다.
TEST(AssetManagerPrepare_CancelReleasesPreparation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));

    auto source = CancelSource::Create(env.allocator);
    REQUIRE(source);
    AssetRequest request = RequestOf(2);
    request.cancel = source.Value().Token();
    auto cancelled = prepare.rig.manager->RequestAsset(request);
    REQUIRE(cancelled);
    ReadyRecord byToken(env.allocator);
    REQUIRE(prepare.rig.manager->OnReady(cancelled.Value(), TaskLane::Game,
                                         RecordReady(env.allocator, byToken)));
    source.Value().Cancel();
    REQUIRE(prepare.rig.Pump());
    CHECK(byToken.error == ErrorCode::Cancelled);
    CHECK(prepare.preparer.live == 0);

    {
        LoadTicket dropped = prepare.rig.Request(2);
        REQUIRE(dropped.IsValid());
        CHECK(prepare.preparer.live == 1);
    }

    REQUIRE(prepare.rig.Pump());
    CHECK(prepare.preparer.live == 0);

    auto scope = prepare.rig.manager->CreateScope();
    REQUIRE(scope);
    ReadyRecord byScope(env.allocator);
    LoadTicket scoped = prepare.Watch(2, byScope, &scope.Value());
    REQUIRE(scoped.IsValid());
    REQUIRE(scope.Value().Revoke());
    REQUIRE(prepare.rig.Pump());
    CHECK(byScope.error == ErrorCode::ScopeClosed);
    CHECK(prepare.preparer.live == 0);

    ReadyRecord byShutdown(env.allocator);
    LoadTicket pending = prepare.Watch(3, byShutdown);
    REQUIRE(pending.IsValid());
    CHECK(prepare.preparer.live == 1);
    REQUIRE(prepare.rig.manager->Shutdown());
    CHECK(byShutdown.error == ErrorCode::ShuttingDown);
    CHECK(prepare.preparer.live == 0);
    CHECK(prepare.preparer.contractViolations == 0);
}

// 겹치는 폐포: 3은 2의 쿠킹 전 기록에 붙는다(기록 하나). 2의 티켓을 놓아도 기록은 3을 위해
// 계속되고 3이 로드된다.
TEST(AssetManagerPrepare_OverlappingClosureOneCancelled) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    LoadTicket two = prepare.rig.Request(2);
    ReadyRecord ready(env.allocator);
    LoadTicket three = prepare.Watch(3, ready);
    REQUIRE(two.IsValid() && three.IsValid());
    CHECK(prepare.preparer.begins == 2 && prepare.preparer.recordsMade == 1);

    two = LoadTicket();
    REQUIRE(prepare.rig.Pump());
    CHECK(prepare.preparer.live == 1);
    REQUIRE(prepare.preparer.Cook(3));
    REQUIRE(prepare.SettleUntil(ready));
    CHECK(ready.error == ErrorCode::None);
    CHECK(prepare.rig.IsLoaded(3) && !prepare.rig.IsLoaded(2));
    CHECK(prepare.preparer.live == 0);
}

// 동기 오류: 색인에 없음 NotFound(진단 MissingDependency), EditorOnly InvalidArgument, 잘못된
// 우선순위 InvalidArgument(준비자에 넘기지 않는다). 티켓·준비 handle은 남지 않는다.
TEST(AssetManagerPrepare_SyncErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.preparer.editorOnly = 3;
    REQUIRE(StartChain(prepare));

    AssetDiagnostic diagnostic;
    CHECK(prepare.rig.manager->RequestAsset(RequestOf(9), &diagnostic).Error() ==
          ErrorCode::NotFound);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(diagnostic.asset == FixedId(9));
    CHECK(prepare.rig.manager->RequestAsset(RequestOf(3), &diagnostic).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(diagnostic.error == ErrorCode::InvalidArgument);
    CHECK(prepare.preparer.begins == 2);
    AssetRequest bad = RequestOf(2);
    bad.priority = static_cast<LoadPriority>(LoadPriorityCount);
    CHECK(prepare.rig.manager->RequestAsset(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(prepare.preparer.begins == 2);
    CHECK(prepare.rig.manager->LoadBlocking(RequestOf(9), "Prepare.Sync").Error() ==
          ErrorCode::NotFound);
    CHECK(prepare.preparer.live == 0);
    const AssetManagerSnapshot snapshot = prepare.Snapshot();
    CHECK(snapshot.liveTickets == 0 && snapshot.preparingTickets == 0);

    // 우선순위는 준비자에 그대로 간다.
    LoadTicket high = prepare.rig.Request(2, nullptr, LoadPriority::High);
    REQUIRE(high.IsValid());
    CHECK(prepare.preparer.lastPriority == LoadPriority::High);
}

// Ready 뒤 로더 요청 동기 실패: 같은 넘기기의 다른 준비가 그 에셋을 빼면(경로 충돌 전이) 로더
// 요청은 NotFound이고 티켓은 그 오류로 끝난다.
TEST(AssetManagerPrepare_ReadyThenRemovedIsNotFound) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    prepare.preparer.autoCook = true;
    prepare.preparer.removeAfter = 3;
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = prepare.Watch(3, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(prepare.rig.Pump());
    CHECK(prepare.preparer.removeResult);
    CHECK(ready.calls == 1);
    CHECK(ready.error == ErrorCode::NotFound);
    CHECK(prepare.preparer.live == 0);
}

namespace {

uint64 PrepareClock(void* context) noexcept {
    uint64& now = *static_cast<uint64*>(context);
    constexpr uint64 Step = 10;
    now += Step;
    return now;
}

} // namespace

// LoadBlocking 준비: CookAndDeliver가 쿠킹·넘기고 로드한다(대기 계수·시간). 상주 대상은 준비 대기가
// 없다. 쿠킹 실패·준비자 Pump 오류는 그 오류다.
TEST(AssetManagerPrepare_LoadBlockingPrepares) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    uint64 now = 0;
    prepare.rig.config.loader.clock = &PrepareClock;
    prepare.rig.config.loader.clockContext = &now;
    REQUIRE(StartChain(prepare));
    auto lease = prepare.rig.manager->LoadBlocking(RequestOf(2), "Prepare.Blocking");
    REQUIRE(lease);
    CHECK(lease.Value().Asset() == FixedId(2));
    CHECK(prepare.rig.IsLoaded(3));
    CHECK(prepare.preparer.cookPumps == 1);
    AssetManagerSnapshot snapshot = prepare.Snapshot();
    CHECK(snapshot.prepareWaits == 1);
    CHECK(snapshot.prepareWaitNanoseconds > 0);
    CHECK(prepare.preparer.live == 0);

    auto resident = prepare.rig.manager->LoadBlocking(RequestOf(3), "Prepare.Resident");
    REQUIRE(resident);
    CHECK(prepare.Snapshot().prepareWaits == 1);

    prepare.preparer.failCook = ErrorCode::CorruptData;
    AssetDiagnostic diagnostic;
    CHECK(prepare.rig.manager->LoadBlocking(RequestOf(1), "Prepare.Fail", &diagnostic).Error() ==
          ErrorCode::CorruptData);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    prepare.preparer.failCook = ErrorCode::None;
    // 준비자 Pump 오류: 대상이 그 Pump에서 끝나지 않았으면(쿠킹 안 함) 그 오류로 끝난다.
    prepare.preparer.pumpError = ErrorCode::OutOfMemory;
    prepare.preparer.stuck = true;
    CHECK(prepare.rig.manager->LoadBlocking(RequestOf(1), "Prepare.PumpError").Error() ==
          ErrorCode::OutOfMemory);
    CHECK(prepare.preparer.live == 0);
    CHECK(prepare.Snapshot().prepareWaits == 3);
    // 그 Pump에서 대상이 Ready가 됐으면 준비자 오류여도 로드한다(AS 22.4절 5 "AS5d3 세부").
    prepare.preparer.stuck = false;
    CHECK(prepare.rig.manager->LoadBlocking(RequestOf(1), "Prepare.PumpErrorReady"));
    CHECK(prepare.preparer.live == 0);
    CHECK(prepare.Snapshot().prepareWaits == 4);
    prepare.preparer.pumpError = ErrorCode::None;
}

namespace {

// CookAndDeliver를 부를 때 붙잡은 IO를 내보낸다(버린 IO가 끝나 Draining이 풀린다).
void PrepareCompleteIo(void* context, AssetPrepareWork work) noexcept {
    if (work == AssetPrepareWork::CookAndDeliver) {
        auto& rig = *static_cast<ManagerRig*>(context);
        rig.io.hold = false;
        rig.io.Complete();
    }
}

} // namespace

// LoadBlocking 중 넘기기가 Draining으로 미뤄지면 로더 완료를 거두어 풀고 새 판을 로드한다.
TEST(AssetManagerPrepare_LoadBlockingWaitsForDraining) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    REQUIRE(PrepareDrainingSlot(prepare, 1));
    prepare.preparer.autoCook = false;
    prepare.preparer.changedKey = 40;
    prepare.preparer.onPump = &PrepareCompleteIo;
    prepare.preparer.onPumpContext = &prepare.rig;
    auto lease = prepare.rig.manager->LoadBlocking(RequestOf(1), "Prepare.Draining");
    REQUIRE(lease);
    CHECK(prepare.preparer.deferrals >= 1);
    REQUIRE(prepare.Entry(1) != nullptr);
    CHECK(prepare.Entry(1)->cookKey == ManifestDigestOf(40));
    CHECK(prepare.Snapshot().prepareWaits == 1);
    CHECK(prepare.preparer.live == 0);
}

// 쿠킹이 끝났어도 Draining으로 미룬 handle은 Pending이다: 티켓은 로더에 요청하지 않는다(옛 항목을
// 읽지 않는다). 버린 IO가 끝나면 다음 Pump가 새 항목을 넘기고 새 판을 로드한다.
TEST(AssetManagerPrepare_DrainingDeferredHandlePending) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    REQUIRE(PrepareDrainingSlot(prepare, 1));
    const usize begun = prepare.rig.io.begun.Size();
    prepare.preparer.changedKey = 41;
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = prepare.Watch(1, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(prepare.rig.Pump());
    CHECK(prepare.preparer.deferrals >= 1);
    CHECK(prepare.Snapshot().preparingTickets == 1);
    CHECK(prepare.rig.io.begun.Size() == begun);
    CHECK(prepare.Entry(1)->cookKey == ManifestDigestOf(1));

    prepare.rig.io.hold = false;
    prepare.rig.io.Complete();
    REQUIRE(prepare.SettleUntil(ready));
    CHECK(ready.error == ErrorCode::None);
    CHECK(prepare.Entry(1)->cookKey == ManifestDigestOf(41));
}

namespace {

// 자식 프로세스 probe다(22.4절 2). 시나리오:
// - stuck: 쿠킹하지 않는 준비자로 LoadBlocking하면 로더 작업이 없어 진전 없음 Fatal이다.
// - sink-add·sink-find: 준비자가 쥐어 둔 sink를 Pump 밖에서 쓰면 Fatal이다.
// 돌아오면 검출이 빠졌다는 뜻이라 0을 돌려준다.
int PrepareFatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    constexpr int ScenarioArgument = 3;
    if (argc <= ScenarioArgument) {
        return 5;
    }

    AssetEnv env;
    if (!env.Ready()) {
        return 2;
    }

    PrepareRig prepare(env);
    if (!StartChain(prepare)) {
        return 3;
    }

    const StringView scenario(argv[ScenarioArgument]);
    if (scenario == StringView("stuck")) {
        prepare.preparer.stuck = true;
        (void)prepare.rig.manager->LoadBlocking(RequestOf(2), "Prepare.Stuck");
        return 0;
    }

    if (!prepare.rig.Pump() || prepare.preparer.lastSink == nullptr) {
        return 4;
    }

    if (scenario == StringView("sink-add")) {
        (void)prepare.preparer.lastSink->AddEntries({}, {}, nullptr);
    } else {
        (void)prepare.preparer.lastSink->FindEntry(FixedId(1));
    }

    return 0;
}

const bool PrepareProbeRegistered =
    rocks::test::RegisterProcessProbe("asset-manager-prepare", &PrepareFatalProbe);

bool PrepareProbeFails(const char* scenario, const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {
        {"--process-probe", 15}, {"asset-manager-prepare", 21}, {scenario, strlen(scenario)}};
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

// 준비자가 CookAndDeliver에서 대상을 Pending으로 두고 기다릴 로더 작업도 없으면 Fatal이다(죽음
// 시험).
TEST(AssetManagerPrepare_LoadBlockingNoProgressIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(PrepareProbeRegistered);
    CHECK(PrepareProbeFails("stuck", "AssetPackagePreparer left a LoadBlocking target pending"));
}

// 준비자가 쥐어 둔 sink를 Pump 밖에서 쓰면 Fatal이다(죽음 시험 — 바꾸기·읽기 모두).
TEST(AssetManagerPrepare_SinkOutsidePumpIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(PrepareProbeRegistered);
    constexpr const char* Outside = "AssetEntrySink used outside AssetPackagePreparer::Pump";
    CHECK(PrepareProbeFails("sink-add", Outside));
    CHECK(PrepareProbeFails("sink-find", Outside));
}

namespace {

// CookAndDeliver를 부를 때 취소한다(넘기기는 Draining으로 미뤄진 채).
void PrepareCancelOnCook(void* context, AssetPrepareWork work) noexcept {
    if (work == AssetPrepareWork::CookAndDeliver) {
        static_cast<CancelSource*>(context)->Cancel();
    }
}

} // namespace

// LoadBlocking 준비 대기 중 취소 토큰이 서면 Cancelled이고 준비 handle을 놓는다.
TEST(AssetManagerPrepare_LoadBlockingCancelled) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    REQUIRE(PrepareDrainingSlot(prepare, 1));
    auto source = CancelSource::Create(env.allocator);
    REQUIRE(source);
    prepare.preparer.changedKey = 42;
    prepare.preparer.onPump = &PrepareCancelOnCook;
    prepare.preparer.onPumpContext = &source.Value();
    AssetRequest request = RequestOf(1);
    request.cancel = source.Value().Token();
    CHECK(prepare.rig.manager->LoadBlocking(request, "Prepare.Cancelled").Error() ==
          ErrorCode::Cancelled);
    CHECK(prepare.preparer.deferrals >= 1);
    CHECK(prepare.preparer.live == 0);
    prepare.preparer.onPump = nullptr;
    prepare.rig.io.hold = false;
    prepare.rig.io.Complete();
    REQUIRE(prepare.rig.Settle());
}

// 내부 Preparing 티켓의 수명: 보류 명령(Cancel·scope Revoke·Shutdown)과 PrimaryAsset 묶음(티켓
// 소멸·Revoke·Shutdown)도 준비 handle을 놓고 각 결과를 준다.
TEST(AssetManagerPrepare_InternalTicketsReleasePreparation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.preparer.Know({1, 2, 3});
    prepare.preparer.primary = 1;
    prepare.preparer.bundles[0].name = "Gameplay";
    prepare.preparer.bundles[0].members[0] = 2;
    prepare.preparer.bundles[0].count = 1;
    prepare.preparer.bundleCount = 1;
    REQUIRE(prepare.Start({3}));
    AssetManager& manager = *prepare.rig.manager;
    const StringView gameplay[] = {"Gameplay"};

    PrepareDeferred cancelled;
    auto command = manager.RunWhenReady(FixedId(2), NotReadyPolicy::Defer, nullptr,
                                        PrepareRunOf(env.allocator, cancelled),
                                        PrepareFailOf(env.allocator, cancelled));
    REQUIRE(command);
    CHECK(prepare.preparer.live == 1);
    REQUIRE(manager.Cancel(command.Value()));
    REQUIRE(prepare.rig.Pump());
    CHECK(cancelled.fails == 1 && cancelled.error == ErrorCode::Cancelled);
    CHECK(prepare.preparer.live == 0);

    auto scope = manager.CreateScope();
    REQUIRE(scope);
    PrepareDeferred revoked;
    auto scoped = manager.RunWhenReady(FixedId(2), NotReadyPolicy::Defer, &scope.Value(),
                                       PrepareRunOf(env.allocator, revoked),
                                       PrepareFailOf(env.allocator, revoked));
    REQUIRE(scoped);
    PrimaryOutcome scopedPrimary(env.allocator);
    auto primaryScoped = manager.LoadPrimaryAsset(FixedId(1), Span<const StringView>(gameplay),
                                                  LoadPriority::Normal, &scope.Value());
    REQUIRE(primaryScoped);
    REQUIRE(manager.OnReady(primaryScoped.Value(), TaskLane::Game,
                            PrepareRecordPrimary(env.allocator, scopedPrimary)));
    CHECK(prepare.preparer.live == 3);
    REQUIRE(scope.Value().Revoke());
    REQUIRE(prepare.rig.Pump());
    CHECK(revoked.fails == 1 && revoked.error == ErrorCode::ScopeClosed);
    CHECK(scopedPrimary.calls == 1 && scopedPrimary.error == ErrorCode::ScopeClosed);
    CHECK(prepare.preparer.live == 0);

    {
        auto dropped = manager.LoadPrimaryAsset(FixedId(1), Span<const StringView>(gameplay));
        REQUIRE(dropped);
        CHECK(prepare.preparer.live == 2);
    }

    REQUIRE(prepare.rig.Pump());
    CHECK(prepare.preparer.live == 0);

    PrepareDeferred shut;
    auto pending =
        manager.RunWhenReady(FixedId(2), NotReadyPolicy::Defer, nullptr,
                             PrepareRunOf(env.allocator, shut), PrepareFailOf(env.allocator, shut));
    REQUIRE(pending);
    PrimaryOutcome shutPrimary(env.allocator);
    auto primaryPending = manager.LoadPrimaryAsset(FixedId(1), Span<const StringView>(gameplay));
    REQUIRE(primaryPending);
    REQUIRE(manager.OnReady(primaryPending.Value(), TaskLane::Game,
                            PrepareRecordPrimary(env.allocator, shutPrimary)));
    CHECK(prepare.preparer.live == 3);
    REQUIRE(manager.Shutdown());
    CHECK(shut.fails == 1 && shut.error == ErrorCode::ShuttingDown);
    CHECK(shutPrimary.calls == 1 && shutPrimary.error == ErrorCode::ShuttingDown);
    CHECK(prepare.preparer.live == 0);
    CHECK(prepare.preparer.contractViolations == 0);
}

// 조회는 준비자가 먼저다: 표에 없는 에셋도 찾고, 색인에서 지운 에셋은 로더 표에 남아 있어도
// NotFound다. EditorOnly 클래스 에셋도 타입은 준다. Shutdown 뒤에는 ShuttingDown이다.
TEST(AssetManagerPrepare_LookupPrefersPreparer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.preparer.Know({1, 2, 3});
    prepare.preparer.editorOnly = 3;
    REQUIRE(prepare.Start({1, 2}));
    {
        AssetManager unstarted(prepare.rig.config);
        CHECK(unstarted.FindByPath("/Game/P1").Error() == ErrorCode::InvalidArgument);
        CHECK(unstarted.AssetType(FixedId(1)).Error() == ErrorCode::InvalidArgument);
    }

    AssetManager& manager = *prepare.rig.manager;
    struct OffThread {
        AssetManager* manager = nullptr;
        ErrorCode path = ErrorCode::None;
        ErrorCode type = ErrorCode::None;
    } off{&manager};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<OffThread*>(context);
                    auto path = state.manager->FindByPath("/Game/P1");
                    state.path = path ? ErrorCode::None : path.Error();
                    auto type = state.manager->AssetType(FixedId(1));
                    state.type = type ? ErrorCode::None : type.Error();
                },
                &off) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(off.path == ErrorCode::WrongThread && off.type == ErrorCode::WrongThread);
    CHECK(manager.FindByPath("/Game/P3").Value() == FixedId(3));
    CHECK(manager.AssetType(FixedId(3)).Value() == TestAssetType());

    prepare.preparer.Forget(2);
    CHECK(manager.Loader().FindByPath("/Game/P2").IsOk());
    CHECK(manager.FindByPath("/Game/P2").Error() == ErrorCode::NotFound);
    CHECK(manager.AssetType(FixedId(2)).Error() == ErrorCode::NotFound);
    CHECK(manager.RequestAsset(RequestOf(2)).Error() == ErrorCode::NotFound);

    REQUIRE(manager.Shutdown());
    CHECK(manager.FindByPath("/Game/P1").Error() == ErrorCode::ShuttingDown);
    CHECK(manager.AssetType(FixedId(1)).Error() == ErrorCode::ShuttingDown);
}

// PrimaryAsset: 판정·bundle은 준비자 답이다. 구성원 티켓은 대표의 쿠킹 전 기록에 붙는다. Estimate는
// 표에 없는 동안 NotReady이고 준비를 시작하지 않는다.
TEST(AssetManagerPrepare_PrimaryBundleMembersPrepared) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.preparer.Know({1, 2, 3});
    prepare.preparer.primary = 1;
    prepare.preparer.bundles[0].name = "Gameplay";
    prepare.preparer.bundles[0].members[0] = 2;
    prepare.preparer.bundles[0].count = 1;
    prepare.preparer.bundleCount = 1;
    REQUIRE(prepare.Start({3}));
    AssetManager& manager = *prepare.rig.manager;
    const StringView gameplay[] = {"gameplay"};
    CHECK(manager.EstimatePrimaryAsset(FixedId(1), Span<const StringView>(gameplay)).Error() ==
          ErrorCode::NotReady);
    CHECK(prepare.preparer.begins == 0);
    CHECK(manager.LoadPrimaryAsset(FixedId(2), {}).Error() == ErrorCode::InvalidArgument);
    const StringView missing[] = {"Visual"};
    CHECK(manager.LoadPrimaryAsset(FixedId(1), Span<const StringView>(missing)).Error() ==
          ErrorCode::NotFound);
    AssetDiagnostic diagnostic;
    CHECK(manager.LoadPrimaryAsset(FixedId(9), {}, LoadPriority::Normal, nullptr, &diagnostic)
              .Error() == ErrorCode::NotFound);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);

    auto ticket = manager.LoadPrimaryAsset(FixedId(1), Span<const StringView>(gameplay));
    REQUIRE(ticket);
    CHECK(prepare.preparer.begins == 2 && prepare.preparer.recordsMade == 1);
    PrimaryOutcome outcome(env.allocator);
    REQUIRE(manager.OnReady(ticket.Value(), TaskLane::Game,
                            PrepareRecordPrimary(env.allocator, outcome)));
    REQUIRE(prepare.preparer.Cook(1));
    for (uint32 round = 0; round < 4 && outcome.calls == 0; ++round) {
        REQUIRE(prepare.rig.Settle());
    }

    CHECK(outcome.calls == 1);
    CHECK(outcome.error == ErrorCode::None && outcome.assets == 2);
    auto footprint = manager.EstimatePrimaryAsset(FixedId(1), Span<const StringView>(gameplay));
    REQUIRE(footprint);
    CHECK(footprint.Value().packages == 2);
    CHECK(prepare.preparer.live == 0);
}

// handle마다 판정: 같은 기록에서 경로 충돌로 빠진 구성원 handle만 Busy이고 대표는 로드된다. 묶음
// 요청은 처음 실패(Busy)다.
TEST(AssetManagerPrepare_MemberBusyOthersReady) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Add(3);
    prepare.preparer.Know({1, 2, 3});
    prepare.preparer.primary = 1;
    prepare.preparer.bundles[0].name = "Gameplay";
    prepare.preparer.bundles[0].members[0] = 2;
    prepare.preparer.bundles[0].count = 1;
    prepare.preparer.bundleCount = 1;
    prepare.preparer.busyMember = 2;
    REQUIRE(prepare.Start({3}));
    ReadyRecord representative(env.allocator);
    ReadyRecord member(env.allocator);
    LoadTicket one = prepare.Watch(1, representative);
    LoadTicket two = prepare.Watch(2, member);
    REQUIRE(one.IsValid() && two.IsValid());
    CHECK(prepare.preparer.recordsMade == 1);
    REQUIRE(prepare.preparer.Cook(1));
    REQUIRE(prepare.SettleUntil(representative));
    REQUIRE(prepare.SettleUntil(member));
    CHECK(representative.error == ErrorCode::None);
    CHECK(member.error == ErrorCode::Busy);
    CHECK(member.diagnostic.asset == FixedId(2));

    prepare.preparer.autoCook = true;
    const StringView gameplay[] = {"Gameplay"};
    auto ticket =
        prepare.rig.manager->LoadPrimaryAsset(FixedId(1), Span<const StringView>(gameplay));
    REQUIRE(ticket);
    PrimaryOutcome outcome(env.allocator);
    REQUIRE(prepare.rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                         PrepareRecordPrimary(env.allocator, outcome)));
    for (uint32 round = 0; round < 4 && outcome.calls == 0; ++round) {
        REQUIRE(prepare.rig.Settle());
    }

    CHECK(outcome.calls == 1 && outcome.error == ErrorCode::Busy);
    CHECK(prepare.preparer.live == 0);
}

// RunWhenReady: 준비자가 있으면 표 밖 id도 받는다(Defer는 준비 뒤 실행, Fail은 NotReady, 색인에
// 없으면 NotFound).
TEST(AssetManagerPrepare_RunWhenReadyOutsideTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    AssetManager& manager = *prepare.rig.manager;
    PrepareDeferred refused;
    CHECK(manager
              .RunWhenReady(FixedId(2), NotReadyPolicy::Fail, nullptr,
                            PrepareRunOf(env.allocator, refused),
                            PrepareFailOf(env.allocator, refused))
              .Error() == ErrorCode::NotReady);
    CHECK(manager
              .RunWhenReady(FixedId(9), NotReadyPolicy::Defer, nullptr,
                            PrepareRunOf(env.allocator, refused),
                            PrepareFailOf(env.allocator, refused))
              .Error() == ErrorCode::NotFound);
    CHECK(prepare.preparer.begins == 0);

    PrepareDeferred deferred;
    auto command = manager.RunWhenReady(FixedId(2), NotReadyPolicy::Defer, nullptr,
                                        PrepareRunOf(env.allocator, deferred),
                                        PrepareFailOf(env.allocator, deferred));
    REQUIRE(command);
    CHECK(prepare.preparer.begins == 1);
    REQUIRE(prepare.preparer.Cook(2));
    for (uint32 round = 0; round < 4 && deferred.runs == 0; ++round) {
        REQUIRE(prepare.rig.Settle());
    }

    CHECK(deferred.runs == 1 && deferred.fails == 0);
    CHECK(refused.runs == 0 && refused.fails == 0);
}

namespace {

struct PumpContextProbe {
    AssetManager* manager = nullptr;
    ErrorCode pump = ErrorCode::None;
    ErrorCode addEntries = ErrorCode::None;
    ErrorCode blocking = ErrorCode::None;
    ErrorCode shutdown = ErrorCode::None;
};

void PrepareProbeContext(void* context, AssetPrepareWork) noexcept {
    auto& probe = *static_cast<PumpContextProbe*>(context);
    auto pumped = probe.manager->Pump(AssetManagerPumpBudget{});
    probe.pump = pumped ? ErrorCode::None : pumped.Error();
    auto added = probe.manager->AddEntries({}, {});
    probe.addEntries = added ? ErrorCode::None : added.Error();
    auto blocked = probe.manager->LoadBlocking(RequestOf(1), "Prepare.InPump");
    probe.blocking = blocked ? ErrorCode::None : blocked.Error();
    auto shut = probe.manager->Shutdown();
    probe.shutdown = shut ? ErrorCode::None : shut.Error();
}

} // namespace

// 준비자 Pump 안에서 AssetManager 공개 상태 변경 API는 WrongContext이고, sink AddEntries는 된다
// (넘긴 항목으로 로드된다).
TEST(AssetManagerPrepare_PreparerPumpContext) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    PumpContextProbe probe{prepare.rig.manager.Get()};
    prepare.preparer.onPump = &PrepareProbeContext;
    prepare.preparer.onPumpContext = &probe;
    prepare.preparer.autoCook = true;
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = prepare.Watch(2, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(prepare.SettleUntil(ready));
    CHECK(probe.pump == ErrorCode::WrongContext);
    CHECK(probe.addEntries == ErrorCode::WrongContext);
    CHECK(probe.blocking == ErrorCode::WrongContext);
    CHECK(probe.shutdown == ErrorCode::WrongContext);
    CHECK(ready.error == ErrorCode::None);
    CHECK(prepare.rig.IsLoaded(2));
}

// 준비자 Pump 오류는 나머지 단계를 막지 않는다: 같은 Pump에서 다른 티켓 callback이 불리고 Pump는
// 처음 오류를 돌려준다.
TEST(AssetManagerPrepare_PreparerPumpErrorContinues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    REQUIRE(StartChain(prepare));
    prepare.preparer.autoCook = true;
    ReadyRecord first(env.allocator);
    REQUIRE(prepare.LoadResident(1, first));

    ReadyRecord again(env.allocator);
    LoadTicket ticket = prepare.Watch(1, again);
    REQUIRE(ticket.IsValid());
    ReadyRecord prepared(env.allocator);
    LoadTicket other = prepare.Watch(2, prepared);
    REQUIRE(other.IsValid());
    prepare.preparer.pumpError = ErrorCode::OutOfMemory;
    auto pumped = prepare.rig.manager->Pump(AssetManagerPumpBudget{});
    CHECK(pumped.Error() == ErrorCode::OutOfMemory);
    CHECK(again.calls == 1 && again.error == ErrorCode::None);
    // 넘기기도 했다(2는 Ready → 로더 요청).
    CHECK(prepare.Snapshot().preparingTickets == 0);
    prepare.preparer.pumpError = ErrorCode::None;
    REQUIRE(prepare.SettleUntil(prepared));
    CHECK(prepared.error == ErrorCode::None);
}

// Discarding 중 재요청: 이미 Discard한 구성원은 준비·덮기를 하고 새 판을 로드한다. 옛 단위는
// Discard를 마치고 RootRef를 놓는다.
TEST(AssetManagerPrepare_DiscardingReRequestLoadsNewVersion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareRig prepare(env);
    prepare.rig.scene.Add(1);
    prepare.rig.scene.Add(2);
    prepare.rig.scene.Hard(1, 2);
    prepare.rig.scene.Hard(2, 1);
    prepare.preparer.Know({1, 2});
    prepare.preparer.autoCook = true;
    REQUIRE(prepare.Start({1, 2}));
    {
        ReadyRecord ready(env.allocator);
        REQUIRE(prepare.LoadResident(1, ready));
    }

    AssetManagerPumpBudget one;
    one.maxDiscards = 1;
    REQUIRE(prepare.rig.Pump(one));
    REQUIRE(prepare.rig.UnitOf(1).found);
    REQUIRE(prepare.rig.UnitOf(1).info.state == ResidentUnitState::Discarding);
    const uint32 begins = prepare.preparer.begins;
    prepare.preparer.changedKey = 50;
    ReadyRecord again(env.allocator);
    LoadTicket ticket = prepare.Watch(1, again);
    REQUIRE(ticket.IsValid());
    CHECK(prepare.preparer.begins == begins + 1);
    REQUIRE(prepare.SettleUntil(again));
    CHECK(again.error == ErrorCode::None);
    CHECK(prepare.Entry(1)->cookKey == ManifestDigestOf(50));
    CHECK(prepare.Entry(2)->cookKey == ManifestDigestOf(50));
    CHECK(prepare.rig.released == 2);
    CHECK(prepare.rig.UnitOf(1).found);
    CHECK(prepare.rig.UnitOf(1).info.state == ResidentUnitState::Resident);
}

// 할당 실패 주입: 티켓 시작의 실패는 그 오류이고 준비 handle이 남지 않는다. 넘기기(sink
// AddEntries)·로더 요청의 실패는 티켓 결과 OutOfMemory다. 다음 시도는 된다.
TEST(AssetManagerPrepare_AllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    PrepareRig prepare(env);
    prepare.allocator = &failing;
    REQUIRE(StartChain(prepare));

    bool started = false;
    uint32 startFailures = 0;
    for (uint64 attempt = 1; attempt <= 100 && !started; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto ticket = prepare.rig.manager->RequestAsset(RequestOf(2));
        failing.DisableFailure();
        if (ticket) {
            started = true;
            continue;
        }

        ++startFailures;
        CHECK(ticket.Error() == ErrorCode::OutOfMemory);
        CHECK(prepare.preparer.live == 0);
    }

    CHECK(started);
    CHECK(startFailures > 0);
    REQUIRE(prepare.rig.Settle());
    CHECK(prepare.preparer.live == 0);

    prepare.preparer.autoCook = true;
    bool loaded = false;
    uint32 deliverFailures = 0;
    for (uint64 attempt = 1; attempt <= 100 && !loaded; ++attempt) {
        ReadyRecord ready(env.allocator);
        LoadTicket ticket = prepare.Watch(2, ready);
        REQUIRE(ticket.IsValid());
        failing.FailOnAttempt(attempt);
        auto pumped = prepare.rig.manager->Pump(AssetManagerPumpBudget{});
        failing.DisableFailure();
        REQUIRE(prepare.SettleUntil(ready));
        CHECK(pumped.IsOk() || pumped.Error() == ErrorCode::OutOfMemory);
        if (ready.error == ErrorCode::None) {
            CHECK(prepare.rig.IsLoaded(2) && prepare.rig.IsLoaded(3));
            loaded = true;
            continue;
        }

        ++deliverFailures;
        CHECK(ready.error == ErrorCode::OutOfMemory);
        CHECK(prepare.preparer.live == 0);
    }

    CHECK(loaded);
    CHECK(deliverFailures > 0);
    CHECK(prepare.preparer.contractViolations == 0);
}

} // namespace manager_prepare_tests_file
