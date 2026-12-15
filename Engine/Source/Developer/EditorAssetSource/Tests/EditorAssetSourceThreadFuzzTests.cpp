#include "EditorAssetSourceManagerSupport.h"
#include "EditorAssetSourceThreadSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <TestSupport/Test.h>

// 에디터 원천 고정 seed 퍼징이다(Docs/Design/AssetSystem 22.4.2 9 AS5f4): Begin·Release·Tick·
// Pump(Deliver)·Pump(CookAndDeliver)·Base 다시 쓰기와 색인 갱신·client 다시 만들기를 seed로 섞는다.
// 연산마다 완료 대기 정지점을 둬 seed가 같으면 결과가 같다(같은 seed 두 번의 연산 기록이 같다).
// 끝 불변식: client마다 모든 에셋을 한 번 더 Begin하고 CookAndDeliver로 비우면 모든 handle이
// Ready나 Failed, sink 항목 수 = DeliveredEntries(오류 주입이 없어 모두 Ready), preparationWaits는
// CookAndDeliver에서만 오르고(Inline은 늘 0), 원천 파괴 뒤 원천 allocator에 남은 할당이 없다.
// Thread·Inline 둘 다 돌고, 같은 seed의 두 방식 끝 항목(에셋별 쿠킹 키)이 같다. 정지점 때문에 준비
// 스레드 일과 Game 호출은 겹치지 않는다 — 일 도중 놓기·저장은 gate 시험(AS5f3b–c)이 본다.
namespace rocks::test::editor_asset_source_thread_fuzz_tests_file {

using namespace rocks::editor_source_test;

// 한 실행의 연산 수다.
constexpr uint32 FuzzOperations = 160;
// client 수와 client마다 쥐는 handle 상한이다.
constexpr uint32 FuzzClientCount = 2;
constexpr usize MaxFuzzHandles = 6;
// 끝에서 비우는 CookAndDeliver 반복 상한이다.
constexpr uint32 DrainRounds = 8;
// 퍼징 seed다(바꾸지 않는다 — 실패를 seed로 재현한다).
constexpr uint64 FuzzSeeds[] = {1, 2, 0x5EED, 0xA55E7F4};
// Begin이 고르는 에셋이다.
constexpr uint64 FuzzAssets[] = {VillainId, HeroId, BaseId, LeafId};
// Base 다시 쓰기가 돌려 쓰는 판 문자열이다(같은 판으로 돌아오면 쿠킹 키도 같다).
constexpr StringView BaseVersions[] = {"1", "2", "3"};
// 기록에 남기는 연산·client 구분 값이다(handle 상태와 섞이지 않게 위 bit에 둔다).
constexpr uint64 OperationMark = 1ull << 40;
constexpr uint64 ClientMark = 1ull << 41;
constexpr uint32 StateShift = 8;

enum class FuzzOp : uint8 {
    Begin,
    Release,
    Tick,
    PumpDeliver,
    PumpCook,
    ChangeBase,
    RecreateClient,
    Count
};

struct FuzzClient {
    explicit FuzzClient(Allocator& allocator) noexcept : sink(allocator), handles(allocator) {
    }

    EditorAssetSourceClient* client = nullptr;
    TestSink sink;
    Array<AssetPrepareHandle> handles;
};

// 한 실행의 결과다.
struct FuzzOutcome {
    explicit FuzzOutcome(Allocator& allocator) noexcept : trace(allocator), finalKeys(allocator) {
    }

    Array<uint64> trace;
    // 끝에 client마다 에셋별(FuzzAssets 순서) 넘긴 쿠킹 키다(없으면 빈 키).
    Array<ContentHash> finalKeys;
    bool terminal = true;
    bool sinksMatch = true;
    bool waitsOnlyInCook = true;
    uint64 waits = 0;
    uint64 leakedAllocations = 0;
    // 빈 실행이 아님을 보이는 수다(쿠킹·끝에 Ready·Failed인 handle).
    uint64 preparations = 0;
    uint32 readyHandles = 0;
    uint32 failedHandles = 0;
};

uint64 ErrorOf(const Result<void>& result) noexcept {
    return static_cast<uint64>(result ? ErrorCode::None : result.Error());
}

// Base를 다른 판으로 다시 쓰고 셸 색인을 잠금 파일 시스템으로 갱신한다(정지점 뒤라 일이 없다).
bool ChangeBase(ThreadScene& thread, StringView version) noexcept {
    const PackageTagInput tags[] = {{"Rocks.TestVersion", version}};
    // 판 문자열 길이가 같아 크기가 같다 — 수정 시각을 바꿔야 색인·해시 돌려주기가 새 내용으로 본다
    // (22.4.2 4 한계).
    ++thread.scene.project.files.modifiedShift;
    thread.scene.project.files.Remove(BasePathText);
    return thread.scene.AddAsset<BaseGameAsset>(BasePathText, BaseId, tags) && thread.Reindex();
}

// client마다 쥔 handle의 상태를 기록에 남긴다.
bool TraceHandles(FuzzClient (&clients)[FuzzClientCount], Array<uint64>& trace) noexcept {
    for (uint32 at = 0; at < FuzzClientCount; ++at) {
        if (!trace.TryPushBack(ClientMark | at)) {
            return false;
        }

        for (const AssetPrepareHandle handle : clients[at].handles) {
            const AssetPrepareStatus status = clients[at].client->Status(handle);
            const uint64 packed = (static_cast<uint64>(status.error) << StateShift) |
                                  static_cast<uint64>(status.state);
            if (!trace.TryPushBack(packed)) {
                return false;
            }
        }
    }

    return true;
}

// handle을 모두 놓고 client를 파괴한 뒤 새로 만든다(sink도 비운다).
bool RecreateClient(EditorAssetSource& source, FuzzClient& slot) noexcept {
    for (const AssetPrepareHandle handle : slot.handles) {
        slot.client->Release(handle);
    }

    slot.handles.Clear();
    source.DestroyClient(*slot.client);
    slot.client = nullptr;
    slot.sink.entries.Clear();
    auto made = source.CreateClient();
    if (!made) {
        return false;
    }

    slot.client = made.Value();
    return true;
}

// 연산 하나를 하고 그 결과 오류를 돌려준다(건너뛴 연산은 None).
uint64 RunOperation(FuzzOp op, RandomStream& random, ThreadScene& thread, EditorAssetSource& source,
                    FuzzClient (&clients)[FuzzClientCount], uint32& versionAt) noexcept {
    FuzzClient& slot = clients[random.NextUInt32Below(FuzzClientCount)];
    switch (op) {
    case FuzzOp::Begin: {
        const uint64 asset = FuzzAssets[random.NextUInt32Below(
            static_cast<uint32>(sizeof(FuzzAssets) / sizeof(FuzzAssets[0])))];
        if (slot.handles.Size() >= MaxFuzzHandles) {
            return 0;
        }

        auto begun = slot.client->Begin(FixedId(asset), LoadPriority::Normal);
        if (!begun) {
            return static_cast<uint64>(begun.Error());
        }

        return slot.handles.TryPushBack(begun.Value())
                   ? 0
                   : static_cast<uint64>(ErrorCode::OutOfMemory);
    }

    case FuzzOp::Release: {
        if (slot.handles.IsEmpty()) {
            return 0;
        }

        const usize at = random.NextUInt32Below(static_cast<uint32>(slot.handles.Size()));
        slot.client->Release(slot.handles[at]);
        (void)slot.handles.TryRemoveAt(at, 1);
        return 0;
    }

    case FuzzOp::Tick:
        return ErrorOf(source.Tick());
    case FuzzOp::PumpDeliver:
        return ErrorOf(slot.client->Pump(slot.sink, AssetPrepareWork::Deliver));
    case FuzzOp::PumpCook:
        return ErrorOf(slot.client->Pump(slot.sink, AssetPrepareWork::CookAndDeliver));
    case FuzzOp::ChangeBase:
        versionAt =
            (versionAt + 1) % static_cast<uint32>(sizeof(BaseVersions) / sizeof(BaseVersions[0]));
        return ChangeBase(thread, BaseVersions[versionAt])
                   ? 0
                   : static_cast<uint64>(ErrorCode::InvalidArgument);
    case FuzzOp::RecreateClient:
        return RecreateClient(source, slot) ? 0 : static_cast<uint64>(ErrorCode::OutOfMemory);
    case FuzzOp::Count:
        break;
    }

    return 0;
}

// seed 하나를 방식 하나로 돈다(자기 AssetEnv·장면·원천 allocator). 장면을 만들지 못하면 거짓이다.
bool RunFuzz(EditorPrepareMode mode, uint64 seed, const char* tag, FuzzOutcome& outcome) noexcept {
    AssetEnv env;
    if (!env.Ready()) {
        return false;
    }

    ThreadScene thread(env, tag);
    if (!thread.scene.ready) {
        return false;
    }

    SystemAllocator owned;
    {
        EditorAssetSourceConfig config = thread.ConfigFor(mode);
        config.allocator = &owned;
        EditorAssetSource source;
        if (!source.Initialize(config)) {
            return false;
        }

        FuzzClient clients[FuzzClientCount] = {FuzzClient(env.allocator),
                                               FuzzClient(env.allocator)};
        for (FuzzClient& slot : clients) {
            auto made = source.CreateClient();
            if (!made) {
                return false;
            }

            slot.client = made.Value();
        }

        RandomStream random(seed);
        uint32 versionAt = 0;
        for (uint32 step = 0; step < FuzzOperations; ++step) {
            const auto op =
                static_cast<FuzzOp>(random.NextUInt32Below(static_cast<uint32>(FuzzOp::Count)));
            const uint64 waitsBefore = ThreadStats(source).preparationWaits;
            const uint64 error = RunOperation(op, random, thread, source, clients, versionAt);
            // 정지점: 넘긴 일의 끝을 기다린다(거두지 않는다 — 다음 Tick·Pump가 거둔다).
            EditorAssetSourceTestAccess::WaitPrepared(source);
            const uint64 waitsAfter = ThreadStats(source).preparationWaits;
            if (waitsAfter != waitsBefore && op != FuzzOp::PumpCook) {
                outcome.waitsOnlyInCook = false;
            }

            if (!outcome.trace.TryPushBack(OperationMark | (static_cast<uint64>(op) << StateShift) |
                                           error) ||
                !TraceHandles(clients, outcome.trace)) {
                return false;
            }
        }

        // 끝: client마다 모든 에셋을 한 번 더 Begin하고(어떤 내력 뒤에도 준비된다) 비운다.
        for (FuzzClient& slot : clients) {
            for (const uint64 asset : FuzzAssets) {
                auto begun = slot.client->Begin(FixedId(asset), LoadPriority::Normal);
                if (!begun || !slot.handles.TryPushBack(begun.Value())) {
                    return false;
                }
            }

            for (uint32 round = 0; round < DrainRounds; ++round) {
                (void)slot.client->Pump(slot.sink, AssetPrepareWork::CookAndDeliver);
            }

            for (const AssetPrepareHandle handle : slot.handles) {
                const AssetPrepareState state = slot.client->Status(handle).state;
                outcome.terminal = outcome.terminal && (state == AssetPrepareState::Ready ||
                                                        state == AssetPrepareState::Failed);
                outcome.readyHandles += state == AssetPrepareState::Ready ? 1u : 0u;
                outcome.failedHandles += state == AssetPrepareState::Failed ? 1u : 0u;
            }

            outcome.sinksMatch =
                outcome.sinksMatch && slot.sink.entries.Size() == slot.client->DeliveredEntries();
            for (const uint64 asset : FuzzAssets) {
                const CookedManifestEntry* entry = slot.sink.FindEntry(FixedId(asset));
                if (!outcome.finalKeys.TryPushBack(entry != nullptr ? entry->cookKey
                                                                    : ContentHash{})) {
                    return false;
                }
            }

            for (const AssetPrepareHandle handle : slot.handles) {
                slot.client->Release(handle);
            }

            slot.handles.Clear();
            source.DestroyClient(*slot.client);
        }

        const EditorAssetSourceStats stats = ThreadStats(source);
        outcome.waits = stats.preparationWaits;
        outcome.preparations = stats.preparations;
    }

    outcome.leakedAllocations = owned.Stats().liveAllocations;
    return true;
}

bool SameTrace(const FuzzOutcome& left, const FuzzOutcome& right) noexcept {
    if (left.trace.Size() != right.trace.Size()) {
        return false;
    }

    for (usize at = 0; at < left.trace.Size(); ++at) {
        if (left.trace[at] != right.trace[at]) {
            return false;
        }
    }

    return true;
}

void CheckSeed(EditorPrepareMode mode, uint64 seed) noexcept {
    SystemAllocator traces;
    FuzzOutcome first(traces);
    FuzzOutcome second(traces);
    REQUIRE(RunFuzz(mode, seed, "source-fuzz-first", first));
    REQUIRE(RunFuzz(mode, seed, "source-fuzz-second", second));
    CHECK(SameTrace(first, second));
    for (const FuzzOutcome* outcome : {&first, &second}) {
        CHECK(outcome->terminal && outcome->sinksMatch && outcome->waitsOnlyInCook);
        CHECK(outcome->leakedAllocations == 0);
        // 오류를 주입하지 않으므로 모두 Ready다.
        CHECK(outcome->preparations > 0 && outcome->readyHandles > 0);
        CHECK(outcome->failedHandles == 0);
        if (mode == EditorPrepareMode::Inline) {
            CHECK(outcome->waits == 0);
        }
    }
}

// Thread 퍼징: seed마다 두 번 돌려 연산 기록이 같고 끝 불변식이 선다.
TEST(EditorAssetSource_ThreadFuzz) {
    for (const uint64 seed : FuzzSeeds) {
        CheckSeed(EditorPrepareMode::Thread, seed);
    }
}

// Inline 퍼징: 같은 연산·불변식이고 기다림은 늘 0이다.
TEST(EditorAssetSource_InlineFuzz) {
    for (const uint64 seed : FuzzSeeds) {
        CheckSeed(EditorPrepareMode::Inline, seed);
    }
}

// 두 방식의 끝 항목이 같다: 같은 seed의 Thread·Inline 실행에서 client마다 에셋별 넘긴 쿠킹 키가
// 같다(해시 돌려주기가 옛 판 해시를 옮기면 Base 계열 키가 갈라진다 — 22.4.2 4).
TEST(EditorAssetSource_FuzzModesAgree) {
    for (const uint64 seed : FuzzSeeds) {
        SystemAllocator keys;
        FuzzOutcome threaded(keys);
        FuzzOutcome inlined(keys);
        REQUIRE(RunFuzz(EditorPrepareMode::Thread, seed, "source-fuzz-thread", threaded));
        REQUIRE(RunFuzz(EditorPrepareMode::Inline, seed, "source-fuzz-inline", inlined));
        REQUIRE(threaded.finalKeys.Size() == inlined.finalKeys.Size());
        for (usize at = 0; at < threaded.finalKeys.Size(); ++at) {
            CHECK(threaded.finalKeys[at] == inlined.finalKeys[at]);
            CHECK(!(threaded.finalKeys[at] == ContentHash{}));
        }
    }
}

} // namespace rocks::test::editor_asset_source_thread_fuzz_tests_file
