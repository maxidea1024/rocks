#include "EditorAssetSourceTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetTestFixtures/BundleAssets.generated.h>
#include <AssetTestFixtures/BundleAssets.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천 Tick 쿠킹 시험이다(Docs/Design/AssetSystem 22.4절 5 "쿠킹 한 번"·"AS5d2b 쿠킹
// 세부"): 기록 고르기(우선순위 → Begin 순번, 붙은 High·놓은 뒤 복귀), 쿠킹 결과·기록 파일·Describe
// 누계, 세션 안·세션 사이 재사용, handle 실패(지움·같은 id 둘·EditorOnly로 바뀜)와 기록 실패(대상
// 오류 진단·색인 낡음), Status 우선(handle 쪽), 기록 병합(경로 재사용의 옛 항목과 참조자 제외,
// verified 동반 축소), 기록 쓰기 실패, 거부, 할당 실패와 고장 상태.
namespace rocks::test::editor_asset_source_tick_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 ShapeId = 2930;
constexpr uint64 StaleId = 2931;
constexpr uint64 StaleTargetId = 2932;
constexpr uint64 NewLeafId = 2933;
// 고정 시계의 한 번 읽기 간격(ns)이다.
constexpr uint64 TickClockStep = 1000;
constexpr StringView VillainPath = "Content/Characters/Villain.rasset";
constexpr StringView BasePath = "Content/Base.rasset";
constexpr StringView LeafPath = "Content/Leaf.rasset";

uint64 StepClock(void* context) noexcept {
    uint64& now = *static_cast<uint64*>(context);
    now += TickClockStep;
    return now;
}

EditorAssetSourceStats TickStats(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

// 상태별 기록 수를 본다.
bool Records(const EditorAssetSource& source, usize pending, usize cooked, usize failed) noexcept {
    const EditorAssetSourceStats stats = TickStats(source);
    return stats.pendingRecords == pending && stats.cookedRecords == cooked &&
           stats.failedRecords == failed;
}

bool Waiting(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    return status.state == AssetPrepareState::Pending && status.error == ErrorCode::None;
}

bool FailedWith(const EditorAssetSourceClient& client, AssetPrepareHandle handle, ErrorCode error,
                AssetDiagnosticCode code, uint64 asset, uint64 related = 0) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    const AssetId relatedId = related == 0 ? AssetId{} : FixedId(related);
    return status.state == AssetPrepareState::Failed && status.error == error &&
           status.diagnostic.code == code && status.diagnostic.asset == FixedId(asset) &&
           status.diagnostic.related == relatedId;
}

// 기록 항목의 id가 ids(오름차순)와 같은지다.
bool RecordIds(const CookedManifest& record, std::initializer_list<uint64> ids) noexcept {
    if (record.entries.Size() != ids.size()) {
        return false;
    }

    for (const uint64 id : ids) {
        if (record.Find(FixedId(id)) == nullptr) {
            return false;
        }
    }

    return true;
}

// 기록 항목 id 목록이다(병합 실패 뒤 그대로인지 본다).
bool SnapshotIds(const CookedManifest& record, Array<AssetId>& out) noexcept {
    out.Clear();
    for (const CookedManifestEntry& entry : record.entries) {
        if (!out.TryPushBack(entry.asset)) {
            return false;
        }
    }

    return true;
}

bool SameIds(const CookedManifest& record, const Array<AssetId>& ids) noexcept {
    if (record.entries.Size() != ids.Size()) {
        return false;
    }

    for (usize at = 0; at < ids.Size(); ++at) {
        if (!(record.entries[at].asset == ids[at])) {
            return false;
        }
    }

    return true;
}

// asset 기록 항목의 원천 루트 패키지 파일 경로다(없으면 빈 값).
bool SourcePackagePath(const CookedManifest& record, uint64 asset,
                       StringBuilderBase& out) noexcept {
    const CookedManifestEntry* entry = record.Find(FixedId(asset));
    return entry != nullptr && out.TryAppend(SourceRoot) && out.TryAppendAscii('/') &&
           AppendCookedPackagePath(out, entry->asset, entry->packageHash);
}

// 디스크 기록 파일의 항목 수다(없거나 깨졌으면 usize 최대).
usize DiskRecordEntries(SourceScene& scene) noexcept {
    if (!scene.project.files.Has(SourceRecord)) {
        return NumericLimits<usize>::Max();
    }

    auto read = ReadCookedManifest(scene.env.allocator, scene.project.files.Bytes(SourceRecord));
    return read ? read.Value().entries.Size() : NumericLimits<usize>::Max();
}

// 콘텐츠 해시가 있는 처리기다(레벨과 prefab이 그렇다). 쿠킹은 기본과 같다.
class HashingTickProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x71C4, 1}, Guid{0x71C4, 2}};
    }

    bool HasContentHash() const noexcept override {
        return true;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        context.contentHash.bytes[0] = 1;
        return CookProcessor::Cook(context);
    }
};

// 늘 실패하는 처리기다. reported면 원인을 이미 로그로 남겼다고 적는다(22.11절).
class FailingTickProcessor final : public CookProcessor {
public:
    explicit FailingTickProcessor(bool reported) noexcept : reported_(reported) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x71C5, 1}, Guid{0x71C5, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        ++calls;
        context.failure->code = AssetDiagnosticCode::InvalidSetting;
        context.failure->reported = reported_;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    mutable uint32 calls = 0;

private:
    bool reported_;
};

// relative 파일 내용을 bytes로 바꾼다(색인은 그대로 — Reindex는 부른 쪽이 한다).
bool ReplaceFile(SourceScene& scene, StringView relative, Span<const uint8> bytes) noexcept {
    Array<uint8> copy(scene.env.allocator);
    if (!copy.TryAppend(bytes)) {
        return false;
    }

    scene.project.files.Remove(relative);
    return static_cast<bool>(scene.project.files.AddFile(relative, copy.View()));
}

// 원천·client 한 벌이다(할당 실패 시험이 고장 상태 뒤 다시 만든다).
struct TickRig {
    explicit TickRig(SourceScene& owner) noexcept : scene(owner) {
    }

    ~TickRig() {
        Reset();
    }

    bool Open(const EditorAssetSourceConfig& config) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(config)) {
            return false;
        }

        source = Move(made.Value());
        auto created = source->CreateClient();
        if (!created) {
            return false;
        }

        client = created.Value();
        return true;
    }

    void Reset() noexcept {
        if (source == nullptr) {
            return;
        }

        if (client != nullptr) {
            source->DestroyClient(*client);
            client = nullptr;
        }

        source.Reset();
    }

    SourceScene& scene;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
};

// 기록의 전체 콘텐츠 해시는 합친 항목의 것이다. 어긋나면 기록을 쓰지 못해 다음 실행이 처음부터
// 쿠킹한다(Docs/Design/GameNetworking 6.69절).
TEST(EditorAssetSource_TickRecordKeepsTheContentHash) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-content");
    REQUIRE(scene.ready);
    const HashingTickProcessor processor;
    const CookProcessorTable processors(env.allocator, env.types, processor);
    EditorAssetSourceConfig config = scene.Config();
    config.processors = &processors;
    TickRig rig(scene);
    REQUIRE(rig.Open(config));
    const auto matches = [&](usize entries) noexcept {
        const CookedManifest& record = rig.source->Record();
        auto disk = ReadCookedManifest(env.allocator, scene.project.files.Bytes(SourceRecord));
        return record.entries.Size() == entries && !(record.contentHash == ContentHash{}) &&
               record.contentHash == ComputeCookedContentHash(record) && disk &&
               disk.Value().entries.Size() == entries &&
               disk.Value().contentHash == record.contentHash;
    };
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    CHECK(matches(3));
    const ContentHash first = rig.source->Record().contentHash;
    // 있던 항목과 새 항목을 합친다.
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    REQUIRE(rig.source->Tick());
    CHECK(matches(4));
    CHECK(rig.source->Record().contentHash != first);
    // 다시 열어도 버리지 않는다.
    rig.client->Release(villain.Value());
    rig.client->Release(leaf.Value());
    rig.Reset();
    REQUIRE(rig.Open(config));
    CHECK(matches(4));
    CHECK(logs.Count(LogLevel::Info, "starting over") == 0);
    CHECK(logs.Count(LogLevel::Warning, "Editor cook") == 0);
}

// 쿠킹 한 번: Pending 기록이 없으면 무동작이다. 기록 하나를 쿠킹하면 결과는 Cooked(handle은
// 넘기기 전이라 Pending), 원천 루트에 패키지가 있고 기록·기록 파일은 폐포 항목이다. Describe 누계와
// 마지막 준비(뿌리·대상·쿠킹·재사용·고정 시계 ns), Info 로그 한 줄. 놓으면 Cooked 기록도 버린다.
TEST(EditorAssetSource_TickCooksRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-cook");
    REQUIRE(scene.ready);
    uint64 now = 0;
    EditorAssetSourceConfig config = scene.Config();
    config.clock = &StepClock;
    config.clockContext = &now;
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    REQUIRE(source.Tick());
    CHECK(TickStats(source).preparations == 0);

    // 같은 에셋의 handle 둘은 한 기록에 붙고 뿌리는 하나다.
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto twice = client.Begin(FixedId(VillainId), LoadPriority::Low);
    REQUIRE(villain && twice);
    CHECK(Records(source, 1, 0, 0));
    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(Waiting(client, villain.Value()) && Waiting(client, twice.Value()));
    CHECK(Records(source, 0, 1, 0));
    const EditorAssetSourceStats stats = TickStats(source);
    CHECK(stats.preparations == 1 && stats.cookedPackages == 3 && stats.reusedPackages == 0);
    CHECK(stats.lastRoot == FixedId(VillainId) && stats.lastTargets == 3 && stats.lastCooked == 3 &&
          stats.lastReused == 0 && stats.lastNanoseconds == TickClockStep);
    CHECK(RecordIds(source.Record(), {BaseId, HeroId, VillainId}));
    CHECK(source.Record().profileId.View() == source.Header().profileId.View());
    CHECK(DiskRecordEntries(scene) == 3);
    CHECK(scene.SourcePackageFiles() >= 3);
    CHECK(logs.Count(LogLevel::Info, "Prepared", "3 assets, 3 cooked, 0 reused") == 1);

    // Pending 기록이 없으면 무동작이다(누계 그대로).
    REQUIRE(source.Tick());
    CHECK(TickStats(source).preparations == 1);
    client.Release(villain.Value());
    CHECK(Records(source, 0, 1, 0));
    client.Release(twice.Value());
    CHECK(Records(source, 0, 0, 0));
    source.DestroyClient(client);
}

// 재사용: 세션 안에서는 Cooked 기록 뒤 같은 폐포의 새 기록이 모두 재사용(verified — 파일 SHA 생략)
// 이고, 다음 세션은 기록 파일을 읽어 겹치는 항목을 재사용하고 나머지만 쿠킹한다.
TEST(EditorAssetSource_TickReusesRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-tick-reuse");
    REQUIRE(scene.ready);
    {
        TickRig rig(scene);
        REQUIRE(rig.Open(scene.Config()));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        REQUIRE(villain);
        REQUIRE(rig.source->Tick());
        // Cooked 기록에는 붙지 않는다 — 새 기록이고 Hero·Base는 이번 세션이 게시한 것이다.
        auto hero = rig.client->Begin(FixedId(HeroId), LoadPriority::Normal);
        REQUIRE(hero);
        CHECK(Records(*rig.source, 1, 1, 0));
        REQUIRE(rig.source->Tick());
        const EditorAssetSourceStats stats = TickStats(*rig.source);
        CHECK(stats.lastTargets == 2 && stats.lastCooked == 0 && stats.lastReused == 2);
        CHECK(stats.preparations == 2 && stats.cookedPackages == 3 && stats.reusedPackages == 2);
        CHECK(RecordIds(rig.source->Record(), {BaseId, HeroId, VillainId}));
        rig.client->Release(villain.Value());
        rig.client->Release(hero.Value());
    }

    const usize packages = scene.SourcePackageFiles();
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    CHECK(RecordIds(rig.source->Record(), {BaseId, HeroId, VillainId}));
    CHECK(scene.SourcePackageFiles() == packages);
    auto hub = rig.client->Begin(FixedId(HubId), LoadPriority::Normal);
    REQUIRE(hub);
    REQUIRE(rig.source->Tick());
    const EditorAssetSourceStats stats = TickStats(*rig.source);
    CHECK(stats.lastTargets == 8 && stats.lastCooked == 5 && stats.lastReused == 3);
    CHECK(RecordIds(rig.source->Record(),
                    {BaseId, DerivedId, HeroId, VillainId, LeafId, CycleAId, CycleBId, HubId}));
    CHECK(DiskRecordEntries(scene) == 8);
    rig.client->Release(hub.Value());
}

// 고르는 순서: 우선순위가 높은 기록 → Begin 순번이 이른 기록. 낮은 기록에 High handle이 붙으면 먼저
// 쿠킹되고, 붙은 High handle을 놓으면 원래 순서로 돌아간다.
TEST(EditorAssetSource_TickPriorityOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-tick-order");
    REQUIRE(scene.ready);
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    EditorAssetSource& source = *rig.source;
    EditorAssetSourceClient& client = *rig.client;
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Low);
    auto cycle = client.Begin(FixedId(CycleAId), LoadPriority::Low);
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(leaf && cycle && hero);
    // CycleB는 CycleA 기록의 폐포에 있다 — 붙어서 그 기록을 High로 올린다.
    auto urgent = client.Begin(FixedId(CycleBId), LoadPriority::High);
    REQUIRE(urgent);
    CHECK(Records(source, 3, 0, 0));
    REQUIRE(source.Tick());
    CHECK(TickStats(source).lastRoot == FixedId(CycleAId));

    // Villain 기록(Low)에 High를 붙였다가 놓으면 Low 순서(Begin 순번)로 돌아간다.
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Low);
    REQUIRE(villain);
    auto raised = client.Begin(FixedId(VillainId), LoadPriority::High);
    REQUIRE(raised);
    CHECK(Records(source, 3, 1, 0));
    client.Release(raised.Value());
    const uint64 order[] = {HeroId, LeafId, VillainId};
    for (const uint64 expected : order) {
        REQUIRE(source.Tick());
        CHECK(TickStats(source).lastRoot == FixedId(expected));
    }

    CHECK(Records(source, 0, 4, 0));
    REQUIRE(source.Tick());
    CHECK(TickStats(source).preparations == 4);
    for (const AssetPrepareHandle handle :
         {leaf.Value(), cycle.Value(), hero.Value(), urgent.Value(), villain.Value()}) {
        CHECK(Waiting(client, handle));
        client.Release(handle);
    }
}

// handle 실패: 쿠킹 때 색인에 없는 에셋(NotFound·MissingFile), 같은 id 파일이 둘인 에셋
// (AlreadyExists·DuplicateAssetId), EditorOnly 클래스가 된 에셋(InvalidArgument·
// NeverCookReferenced)은 그 handle만 실패이고 나머지 뿌리는 쿠킹된다. 남은 뿌리가 없으면 기록은
// Failed이고 기록 실패는 비어 있다(handle 실패가 답한다).
TEST(EditorAssetSource_TickHandleFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-handles");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddAsset<TestAsset>("Content/Shape.rasset", ShapeId, {}));
    REQUIRE(scene.Reindex());
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    EditorAssetSource& source = *rig.source;
    EditorAssetSourceClient& client = *rig.client;
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto villainAgain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    auto base = client.Begin(FixedId(BaseId), LoadPriority::Normal);
    auto shape = client.Begin(FixedId(ShapeId), LoadPriority::Low);
    REQUIRE(villain && villainAgain && hero && base && shape);
    CHECK(Records(source, 2, 0, 0));

    // Villain을 지우고 Hero 파일을 하나 더 둔다. Shape는 EditorOnly 클래스로 바꾼다.
    scene.project.files.Remove(VillainPath);
    REQUIRE(
        scene.project.files.AddFile("Content/HeroCopy.rasset", scene.project.sources.hero.View()));
    scene.project.files.Remove("Content/Shape.rasset");
    REQUIRE(scene.AddAsset<asset_fixture::EditorToolAsset>("Content/Shape.rasset", ShapeId, {}));
    REQUIRE(scene.Reindex());

    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(FailedWith(client, villain.Value(), ErrorCode::NotFound, AssetDiagnosticCode::MissingFile,
                     VillainId));
    CHECK(FailedWith(client, villainAgain.Value(), ErrorCode::NotFound,
                     AssetDiagnosticCode::MissingFile, VillainId));
    // 에셋마다 Error 하나이고(기다린 handle이 둘이어도) 받은 쪽은 다시 남기지 않는다(22.11절).
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "MissingFile") == 1);
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "DuplicateAssetId") == 1);
    CHECK(logs.Count(LogLevel::Error, "") == 2);
    CHECK(client.Status(villain.Value()).diagnostic.reported &&
          client.Status(villainAgain.Value()).diagnostic.reported &&
          client.Status(hero.Value()).diagnostic.reported);
    CHECK(FailedWith(client, hero.Value(), ErrorCode::AlreadyExists,
                     AssetDiagnosticCode::DuplicateAssetId, HeroId));
    CHECK(Waiting(client, base.Value()));
    CHECK(TickStats(source).lastTargets == 1);
    CHECK(RecordIds(source.Record(), {BaseId}));
    CHECK(Records(source, 1, 1, 0));

    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(FailedWith(client, shape.Value(), ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::NeverCookReferenced, ShapeId));
    CHECK(logs.Count(LogLevel::Error, "NeverCookReferenced") == 1);
    CHECK(logs.Count(LogLevel::Error, "") == 1);
    CHECK(client.Status(shape.Value()).diagnostic.reported);
    CHECK(Records(source, 0, 1, 1));
    const EditorAssetSourceStats stats = TickStats(source);
    CHECK(stats.preparations == 2 && stats.lastRoot == FixedId(ShapeId) && stats.lastTargets == 0);
    for (const AssetPrepareHandle handle :
         {villain.Value(), villainAgain.Value(), hero.Value(), base.Value(), shape.Value()}) {
        client.Release(handle);
    }

    CHECK(Records(source, 0, 0, 0));
}

// 처리기가 원인을 이미 남긴 실패는 이 층이 Error로 되풀이하지 않는다. 남기지 않은 실패는 이 층이
// Error 하나로 남긴다. handle이 받는 진단은 둘 다 남겼다고 적혀 있고 상태는 같다(22.11절 EPS23–25).
TEST(EditorAssetSource_TickReportedFailures) {
    for (const bool reported : {false, true}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        SourceLogs logs;
        SourceScene scene(env, "source-tick-reported");
        REQUIRE(scene.ready);
        const FailingTickProcessor processor(reported);
        const CookProcessorTable processors(env.allocator, env.types, processor);
        EditorAssetSourceConfig config = scene.Config();
        config.processors = &processors;
        TickRig rig(scene);
        REQUIRE(rig.Open(config));
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(leaf);
        logs.Clear();
        REQUIRE(rig.source->Tick());
        CHECK(FailedWith(*rig.client, leaf.Value(), ErrorCode::InvalidArgument,
                         AssetDiagnosticCode::InvalidSetting, LeafId));
        CHECK(rig.client->Status(leaf.Value()).diagnostic.reported);
        CHECK(logs.Count(LogLevel::Error, "") == (reported ? 0u : 1u));
        CHECK(logs.Count(reported ? LogLevel::Info : LogLevel::Error,
                         "Editor source preparation of", "InvalidSetting") == 1);
        rig.client->Release(leaf.Value());
    }
}

// 쿠킹 함수가 할당 실패로 끝나도 그 전에 실패한 에셋의 원인은 로그에 남는다(22.11절 — 전에는 함수
// 오류만 남아 원인이 사라졌다). 할당을 하나씩 실패시켜 처리기가 실패한 뒤의 함수 오류를 만든다.
TEST(EditorAssetSource_TickFunctionErrorKeepsDiagnostics) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-function-error");
    REQUIRE(scene.ready);
    const FailingTickProcessor processor(false);
    const CookProcessorTable processors(env.allocator, env.types, processor);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    config.processors = &processors;
    uint32 kept = 0;
    bool done = false;
    for (uint64 attempt = 1; !done; ++attempt) {
        REQUIRE(attempt < 100000);
        TickRig rig(scene);
        REQUIRE(rig.Open(config));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        REQUIRE(villain);
        logs.Clear();
        processor.calls = 0;
        failing.FailOnAttempt(attempt);
        (void)rig.source->Tick();
        done = failing.Attempts() < attempt;
        failing.DisableFailure();
        const AssetPrepareStatus status = rig.client->Status(villain.Value());
        REQUIRE(status.state == AssetPrepareState::Failed);
        CHECK(status.diagnostic.reported && logs.Count(LogLevel::Error, "") > 0);
        // 처리기가 둘째 에셋에 닿았으면 첫 에셋의 진단은 이미 모였다.
        if (status.error == ErrorCode::OutOfMemory && processor.calls >= 2) {
            CHECK(logs.Count(LogLevel::Error, "InvalidSetting") > 0);
            ++kept;
        }

        rig.client->Release(villain.Value());
    }

    CHECK(kept > 0);
}

// 기록 실패: 대상 계산의 오류 진단(지운 Hard 의존 — MissingDependency)은 기록 전체의 Failed이고
// 그 기록의 handle Status가 답한다. handle 실패와 기록 실패가 함께면 handle 쪽이 이긴다. 색인보다
// 새 디스크 패키지의 Hard 의존이 폐포 밖이면 색인 낡음(NotFound·진단 MissingDependency, Error
// 로그)이다. 실패한
// 기록은 기록 파일을 바꾸지 않는다.
TEST(EditorAssetSource_TickRecordFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-records");
    REQUIRE(scene.ready);
    // Stale: 색인에는 의존이 없고 디스크 판은 StaleTarget을 Hard로 가리킨다.
    ObjectRegistry& registry = *env.source;
    RootRef<Package> targetPackage;
    RootRef<Package> stalePackage;
    const ObjectHandle target = MakeAsset<TestAsset>(registry, StaleTargetId, targetPackage);
    const ObjectHandle stale = MakeAsset<TestAsset>(registry, StaleId, stalePackage);
    REQUIRE(!target.IsNull() && !stale.IsNull());
    const Array<uint8> targetBytes =
        Write(env.allocator, registry, targetPackage.Handle(), EditorOptions());
    const Array<uint8> plainBytes =
        Write(env.allocator, registry, stalePackage.Handle(), EditorOptions());
    TestAsset* staleValue = Pointer<TestAsset>(registry, stale);
    REQUIRE(staleValue != nullptr);
    REQUIRE(registry.SetReference(registry.OwnerAccess(), stale, staleValue->hard, target));
    const Array<uint8> linkedBytes =
        Write(env.allocator, registry, stalePackage.Handle(), EditorOptions());
    REQUIRE(!targetBytes.IsEmpty() && !plainBytes.IsEmpty() && !linkedBytes.IsEmpty());
    REQUIRE(scene.project.files.AddFile("Content/StaleTarget.rasset", targetBytes.View()));
    REQUIRE(scene.project.files.AddFile("Content/Stale.rasset", plainBytes.View()));
    REQUIRE(scene.Reindex());

    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    EditorAssetSource& source = *rig.source;
    EditorAssetSourceClient& client = *rig.client;
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    auto staleHandle = client.Begin(FixedId(StaleId), LoadPriority::Low);
    auto hub = client.Begin(FixedId(HubId), LoadPriority::Low);
    REQUIRE(villain && hero && staleHandle && hub);

    // Villain을 지우고(handle 실패) Base를 지운다(Hero의 Hard 의존 — 대상 오류 진단).
    scene.project.files.Remove(VillainPath);
    scene.project.files.Remove(BasePath);
    REQUIRE(scene.Reindex());
    // Stale 파일만 색인 뒤에 바꾼다(색인은 의존 없는 판).
    REQUIRE(ReplaceFile(scene, "Content/Stale.rasset", linkedBytes.View()));
    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(FailedWith(client, villain.Value(), ErrorCode::NotFound, AssetDiagnosticCode::MissingFile,
                     VillainId));
    const AssetPrepareStatus heroStatus = client.Status(hero.Value());
    CHECK(heroStatus.state == AssetPrepareState::Failed &&
          heroStatus.diagnostic.code == AssetDiagnosticCode::MissingDependency &&
          heroStatus.diagnostic.asset == FixedId(HeroId) &&
          heroStatus.diagnostic.related == FixedId(BaseId) && heroStatus.error != ErrorCode::None);
    CHECK(Records(source, 2, 0, 1));
    CHECK(source.Record().entries.IsEmpty());
    CHECK(!scene.project.files.Has(SourceRecord));
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "MissingDependency") == 1);
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "MissingFile") == 1);
    CHECK(logs.Count(LogLevel::Error, "") == 2);
    CHECK(heroStatus.diagnostic.reported && client.Status(villain.Value()).diagnostic.reported);

    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(FailedWith(client, staleHandle.Value(), ErrorCode::NotFound,
                     AssetDiagnosticCode::MissingDependency, StaleId, StaleTargetId));
    CHECK(logs.Count(LogLevel::Error, "outside the closure", "the asset index is stale") == 1);
    CHECK(logs.Count(LogLevel::Error, "") == 1);
    CHECK(client.Status(staleHandle.Value()).diagnostic.reported);
    CHECK(Records(source, 1, 0, 2));
    CHECK(source.Record().entries.IsEmpty());
    // Hub는 지운 Hard 의존이 둘이다(Base·Villain) — 가장 앞 진단(related Base)이 답한다.
    REQUIRE(source.Tick());
    const AssetPrepareStatus hubStatus = client.Status(hub.Value());
    CHECK(hubStatus.state == AssetPrepareState::Failed &&
          hubStatus.diagnostic.code == AssetDiagnosticCode::MissingDependency &&
          hubStatus.diagnostic.asset == FixedId(HubId) &&
          hubStatus.diagnostic.related == FixedId(BaseId));
    CHECK(Records(source, 0, 0, 3));
    for (const AssetPrepareHandle handle :
         {villain.Value(), hero.Value(), staleHandle.Value(), hub.Value()}) {
        client.Release(handle);
    }
}

// 기록 병합: 새 항목과 경로 키가 같은 다른 id의 기록 항목(경로 재사용)과 그것을 Hard로 가리키는
// 항목을 뺀다(Info 로그). 남은 항목의 verified 표지는 함께 줄어 이어지는 재사용이 맞다.
TEST(EditorAssetSource_TickMergesRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-merge");
    REQUIRE(scene.ready);
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    EditorAssetSource& source = *rig.source;
    EditorAssetSourceClient& client = *rig.client;
    auto hub = client.Begin(FixedId(HubId), LoadPriority::Normal);
    REQUIRE(hub);
    REQUIRE(source.Tick());
    CHECK(source.Record().entries.Size() == 8);
    client.Release(hub.Value());

    // Leaf 경로를 다른 id의 새 에셋이 쓴다(Hub는 옛 Leaf를 Hard로 가리킨다).
    scene.project.files.Remove(LeafPath);
    REQUIRE(scene.AddAsset<TestAsset>(LeafPath, NewLeafId, {}));
    REQUIRE(scene.Reindex());
    auto fresh = client.Begin(FixedId(NewLeafId), LoadPriority::Normal);
    REQUIRE(fresh);
    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(Waiting(client, fresh.Value()));
    CHECK(logs.Count(LogLevel::Info, "dropped 2 stale entries") == 1);
    CHECK(RecordIds(source.Record(),
                    {BaseId, DerivedId, HeroId, VillainId, CycleAId, CycleBId, NewLeafId}));
    CHECK(DiskRecordEntries(scene) == 7);

    // 남은 항목의 verified 표지가 맞게 줄었다 — Villain 폐포는 모두 재사용이다.
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(source.Tick());
    const EditorAssetSourceStats stats = TickStats(source);
    CHECK(stats.lastTargets == 3 && stats.lastReused == 3 && stats.lastCooked == 0);
    client.Release(fresh.Value());
    client.Release(villain.Value());
}

// 기록 쓰기 실패는 Warning 로그이고 준비는 Cooked다(메모리 기록은 갱신 — 다음 세션은 빈 기록으로
// 다시 쿠킹한다).
TEST(EditorAssetSource_TickRecordWriteFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-write");
    REQUIRE(scene.ready);
    {
        TickRig rig(scene);
        REQUIRE(rig.Open(scene.Config()));
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(leaf);
        scene.project.files.faults.replace = MemoryError;
        logs.Clear();
        REQUIRE(rig.source->Tick());
        scene.project.files.faults.replace = platform::FileStatus{};
        CHECK(Waiting(*rig.client, leaf.Value()));
        CHECK(RecordIds(rig.source->Record(), {LeafId}));
        CHECK(!scene.project.files.Has(SourceRecord));
        CHECK(logs.Count(LogLevel::Warning, "could not be written") == 1);
        rig.client->Release(leaf.Value());
    }

    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    CHECK(rig.source->Record().entries.IsEmpty());
}

// 거부: Initialize 전 InvalidArgument, 다른 스레드 WrongThread(표 그대로).
TEST(EditorAssetSource_TickRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-tick-rejects");
    REQUIRE(scene.ready);
    EditorAssetSource idle;
    CHECK(idle.Tick().Error() == ErrorCode::InvalidArgument);

    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    struct Call {
        EditorAssetSource* source = nullptr;
        ErrorCode error = ErrorCode::None;
    } call{rig.source.Get()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Call*>(context);
                    state.error = state.source->Tick().Error();
                },
                &call) == platform::ThreadStatus::Success);
    (void)thread.Join();
    CHECK(call.error == ErrorCode::WrongThread);
    CHECK(Records(*rig.source, 1, 0, 0));
    CHECK(TickStats(*rig.source).preparations == 0);
    rig.client->Release(leaf.Value());
}

// 할당 실패: 시도마다 빈 기록의 새 원천으로 같은 쿠킹(Villain 폐포)을 돌려 n번째 할당 하나를
// 실패시킨다. 결과는 셋 중 하나다.
// - 기록 실패: OutOfMemory이고 메모리 기록은 그대로(빈 기록)다. 다른 Pending 기록은 그대로다.
// - 기록 쓰기 실패: Warning 뒤 Cooked이고 기록 파일이 없다.
// - 흡수: 실패해도 다른 길로 가는 할당(객체 시스템의 GC 참조 위치 표)이면 기준 결과다.
// 실패 지점을 지나면 기준 결과다. 할당 하나의 실패로는 패키지 닫기가 실패하지 않는다(쿠킹이 이미
// 닫았다 — 고장 상태는 EditorAssetSource_TickBrokenSource).
TEST(EditorAssetSource_TickAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-tick-oom");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    uint32 recordFailures = 0;
    uint32 writeFailures = 0;
    bool done = false;
    for (uint64 attempt = 1; !done; ++attempt) {
        REQUIRE(attempt < 100000);
        scene.project.files.Remove(SourceRecord);
        TickRig rig(scene);
        REQUIRE(rig.Open(config));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Low);
        REQUIRE(villain && leaf);
        failing.FailOnAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        const bool injected = failing.Attempts() >= attempt;
        failing.DisableFailure();
        REQUIRE(ticked);
        CHECK(Waiting(*rig.client, leaf.Value()));
        if (rig.client->Status(villain.Value()).state == AssetPrepareState::Failed) {
            CHECK(FailedWith(*rig.client, villain.Value(), ErrorCode::OutOfMemory,
                             AssetDiagnosticCode::None, VillainId));
            CHECK(rig.source->Record().entries.IsEmpty());
            CHECK(Records(*rig.source, 1, 0, 1));
            ++recordFailures;
        } else {
            CHECK(Waiting(*rig.client, villain.Value()));
            CHECK(RecordIds(rig.source->Record(), {BaseId, HeroId, VillainId}));
            CHECK(Records(*rig.source, 1, 1, 0));
            if (DiskRecordEntries(scene) == NumericLimits<usize>::Max()) {
                CHECK(injected);
                ++writeFailures;
            } else {
                CHECK(DiskRecordEntries(scene) == 3);
                done = !injected;
            }
        }

        rig.client->Release(villain.Value());
        rig.client->Release(leaf.Value());
    }

    CHECK(recordFailures > 0);
    CHECK(writeFailures > 0);

    // 비지 않은 기록에 새 폐포(Leaf)를 병합한다. 실패하면 메모리 기록 id는 Tick 전과 같다(새 배열에
    // 만들고 성공하면 바꾼다). 흡수·쓰기 실패로 Leaf가 들어간 뒤는 재사용 경로다.
    TickRig rig(scene);
    REQUIRE(rig.Open(config));
    auto first = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(first);
    REQUIRE(rig.source->Tick());
    Array<AssetId> before(env.allocator);
    uint32 mergeFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 100000);
        auto fresh = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(fresh);
        REQUIRE(SnapshotIds(rig.source->Record(), before));
        failing.FailOnAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        const bool injected = failing.Attempts() >= attempt;
        failing.DisableFailure();
        REQUIRE(ticked);
        const AssetPrepareStatus status = rig.client->Status(fresh.Value());
        rig.client->Release(fresh.Value());
        if (status.state == AssetPrepareState::Failed) {
            CHECK(status.error == ErrorCode::OutOfMemory);
            CHECK(SameIds(rig.source->Record(), before));
            ++mergeFailures;
            continue;
        }

        CHECK(RecordIds(rig.source->Record(), {BaseId, HeroId, VillainId, LeafId}));
        if (!injected) {
            break;
        }
    }

    CHECK(mergeFailures > 0);
    // 재사용 경로: 이번 세션이 게시한 폐포(verified)를 다시 준비한다. 실패하면 놓고 다시 Begin한다.
    uint32 reuseFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 100000);
        auto again = rig.client->Begin(FixedId(HeroId), LoadPriority::Normal);
        REQUIRE(again);
        failing.FailOnAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        const bool injected = failing.Attempts() >= attempt;
        failing.DisableFailure();
        REQUIRE(ticked);
        const AssetPrepareStatus status = rig.client->Status(again.Value());
        rig.client->Release(again.Value());
        if (status.state == AssetPrepareState::Failed) {
            CHECK(status.error == ErrorCode::OutOfMemory);
            CHECK(RecordIds(rig.source->Record(), {BaseId, HeroId, VillainId, LeafId}));
            ++reuseFailures;
            continue;
        }

        CHECK(TickStats(*rig.source).lastReused == 2);
        if (!injected) {
            break;
        }
    }

    CHECK(reuseFailures > 0);
    rig.client->Release(first.Value());
}

// verified 표지 축소: 디스크 기록에서 읽은 항목(표지 0)과 이번 세션이 게시한 항목(1)이 섞인
// 기록에서 병합이 1인 항목(옛 Leaf)과 그 참조자(Hub)를 빼면 뒤 항목의 표지가 함께 당겨져야 한다.
// 표지 0인 CycleA 파일을 같은 크기로 손상시키면 재사용하지 않고(SHA 확인) 다시
// 쿠킹한다(CorruptEntry 경고).
TEST(EditorAssetSource_TickVerifiedMarks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-verified");
    REQUIRE(scene.ready);
    {
        TickRig rig(scene);
        REQUIRE(rig.Open(scene.Config()));
        auto hub = rig.client->Begin(FixedId(HubId), LoadPriority::Normal);
        REQUIRE(hub);
        REQUIRE(rig.source->Tick());
        rig.client->Release(hub.Value());
    }

    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    EditorAssetSource& source = *rig.source;
    EditorAssetSourceClient& client = *rig.client;
    // Leaf만 이번 세션 표지 1이다(SHA 확인 뒤 재사용).
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    CHECK(TickStats(source).lastReused == 1);
    client.Release(leaf.Value());
    scene.project.files.Remove(LeafPath);
    REQUIRE(scene.AddAsset<TestAsset>(LeafPath, NewLeafId, {}));
    REQUIRE(scene.Reindex());
    auto fresh = client.Begin(FixedId(NewLeafId), LoadPriority::Normal);
    REQUIRE(fresh);
    REQUIRE(source.Tick());
    CHECK(RecordIds(source.Record(),
                    {BaseId, DerivedId, HeroId, VillainId, CycleAId, CycleBId, NewLeafId}));

    StringBuilder<192> cyclePath(env.allocator);
    REQUIRE(SourcePackagePath(source.Record(), CycleAId, cyclePath));
    Array<uint8> corrupt(env.allocator);
    REQUIRE(corrupt.TryAppend(scene.project.files.Bytes(cyclePath.View())));
    REQUIRE(!corrupt.IsEmpty());
    corrupt[0] = static_cast<uint8>(corrupt[0] ^ 0xff);
    REQUIRE(ReplaceFile(scene, cyclePath.View(), corrupt.View()));
    auto cycle = client.Begin(FixedId(CycleAId), LoadPriority::Normal);
    REQUIRE(cycle);
    logs.Clear();
    REQUIRE(source.Tick());
    CHECK(Waiting(client, cycle.Value()));
    const EditorAssetSourceStats stats = TickStats(source);
    CHECK(stats.lastTargets == 2 && stats.lastCooked == 1 && stats.lastReused == 1);
    CHECK(logs.Count(LogLevel::Warning, "CorruptEntry") == 1);
    client.Release(fresh.Value());
    client.Release(cycle.Value());
}

// 쿠킹 캐시 고장: 원천 루트의 패키지 파일이 기록과 다르면(손상) 재사용하지 않고 다시 쿠킹해
// 바꾼다(경고 CorruptEntry 로그). 쿠킹 실행 단계의 오류 진단(원본 패키지를 읽을 수 없음 — 진단의
// error 칸)은 기록 전체의 Failed이고 Status의 error는 그 칸이다.
TEST(EditorAssetSource_TickCacheFaults) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-cache");
    REQUIRE(scene.ready);
    {
        TickRig rig(scene);
        REQUIRE(rig.Open(scene.Config()));
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(leaf);
        REQUIRE(rig.source->Tick());
        rig.client->Release(leaf.Value());
    }

    // Leaf 패키지 파일 첫 byte를 뒤집는다(크기 그대로).
    StringBuilder<128> prefix(env.allocator);
    REQUIRE(prefix.TryAppendFormat("{}/Packages/", SourceRoot));
    String packagePath(env.allocator);
    for (usize index = 0; index < scene.project.files.NodeCount(); ++index) {
        const StringView name = scene.project.files.NodeName(index);
        if (name.StartsWith(prefix.View(), StringComparison::CaseSensitive) &&
            name.EndsWith(".rpkg", StringComparison::CaseSensitive)) {
            REQUIRE(packagePath.TryAssign(name));
        }
    }

    REQUIRE(!packagePath.IsEmpty());
    Array<uint8> corrupt(env.allocator);
    REQUIRE(corrupt.TryAppend(scene.project.files.Bytes(packagePath.View())));
    corrupt[0] = static_cast<uint8>(corrupt[0] ^ 0xff);
    REQUIRE(ReplaceFile(scene, packagePath.View(), corrupt.View()));
    {
        TickRig rig(scene);
        REQUIRE(rig.Open(scene.Config()));
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(leaf);
        logs.Clear();
        REQUIRE(rig.source->Tick());
        CHECK(Waiting(*rig.client, leaf.Value()));
        const EditorAssetSourceStats stats = TickStats(*rig.source);
        CHECK(stats.lastCooked == 1 && stats.lastReused == 0);
        CHECK(logs.Count(LogLevel::Warning, "CorruptEntry") == 1);
        CHECK(scene.project.files.Bytes(packagePath.View())[0] != corrupt[0]);
        rig.client->Release(leaf.Value());
    }

    // 원본 Leaf를 읽을 수 없게 한다(크기 그대로 — 색인의 콘텐츠 해시는 그대로 쓰인다). 빈 기록으로
    // 시작해 쿠킹 실행 단계가 연다.
    Array<uint8> leafBytes(env.allocator);
    REQUIRE(leafBytes.TryAppend(scene.project.files.Bytes(LeafPath)));
    scene.project.files.Remove(LeafPath);
    REQUIRE(scene.project.files.AddFile(LeafPath, leafBytes.View(), MemoryFault::Read));
    scene.project.files.Remove(SourceRecord);
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    logs.Clear();
    REQUIRE(rig.source->Tick());
    const AssetPrepareStatus status = rig.client->Status(leaf.Value());
    CHECK(status.state == AssetPrepareState::Failed && status.error != ErrorCode::None &&
          status.error != ErrorCode::InvalidArgument && status.diagnostic.asset == FixedId(LeafId));
    CHECK(Records(*rig.source, 0, 0, 1));
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of") >= 1);
    rig.client->Release(leaf.Value());
}

// 고장 상태: 메모리 부족이 이어져 쿠킹이 패키지를 연 채 실패하고 닫기도 실패하면 Tick은 그 오류다
// (Error 로그). 그 기록은 Failed, 남은 Pending 기록도 그 오류로 Failed다(진단 None, asset = 뿌리).
// 이후 Tick·Begin은 같은 오류다. Describe·Release·DestroyClient·파괴는 된다. 원천을 다시 만들면
// 쿠킹된다.
TEST(EditorAssetSource_TickBrokenSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-tick-broken");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    bool broken = false;
    for (uint64 attempt = 1; !broken; ++attempt) {
        REQUIRE(attempt < 100000);
        scene.project.files.Remove(SourceRecord);
        TickRig rig(scene);
        REQUIRE(rig.Open(config));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Low);
        REQUIRE(villain && leaf);
        logs.Clear();
        failing.FailFromAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        failing.DisableFailure();
        // 계속되는 실패라 쿠킹은 늘 실패한다(지점을 지나 성공하면 닫기 실패에 닿지 못한 것이다).
        REQUIRE(rig.client->Status(villain.Value()).state == AssetPrepareState::Failed);
        if (ticked) {
            CHECK(Waiting(*rig.client, leaf.Value()));
            rig.client->Release(villain.Value());
            rig.client->Release(leaf.Value());
            continue;
        }

        broken = true;
        CHECK(ticked.Error() == ErrorCode::OutOfMemory);
        CHECK(logs.Count(LogLevel::Error, "could not close opened packages",
                         "the source is broken") == 1);
        CHECK(FailedWith(*rig.client, villain.Value(), ErrorCode::OutOfMemory,
                         AssetDiagnosticCode::None, VillainId));
        CHECK(FailedWith(*rig.client, leaf.Value(), ErrorCode::OutOfMemory,
                         AssetDiagnosticCode::None, LeafId));
        CHECK(rig.client->Status(villain.Value()).diagnostic.reported &&
              rig.client->Status(leaf.Value()).diagnostic.reported);
        CHECK(Records(*rig.source, 0, 0, 2));
        CHECK(rig.source->Tick().Error() == ErrorCode::OutOfMemory);
        CHECK(rig.client->Begin(FixedId(HeroId), LoadPriority::Normal).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(TickStats(*rig.source).preparations == 1);
        rig.client->Release(villain.Value());
        rig.client->Release(leaf.Value());
        CHECK(Records(*rig.source, 0, 0, 0));
    }

    // 다시 만든 원천은 정상이다.
    TickRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    CHECK(Waiting(*rig.client, villain.Value()));
    rig.client->Release(villain.Value());
}

} // namespace rocks::test::editor_asset_source_tick_tests_file
