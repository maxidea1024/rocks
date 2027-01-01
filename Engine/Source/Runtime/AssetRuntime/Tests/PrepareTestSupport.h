#pragma once

#include "LoaderTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <Base/InitializerList.h>

// 손으로 돌리는 패키지 준비자다(Docs/Design/AssetSystem 22.4절 2 — AS5b). AssetManager 준비 시험
// (ManagerPrepareTests)과 EngineAssets 원천 모드 시험(22.4.1 AS5e2)이 같이 쓴다.
// 장면(LoaderScene)의 매니페스트 항목을 넘기고, 시험이 Cook·Fail로 기록을 끝낸다.
namespace rocks::asset_test {

inline constexpr uint32 PrepMaxRecords = 16;
inline constexpr uint32 PrepMaxHandles = 32;
inline constexpr uint32 PrepMaxClosure = 8;
inline constexpr uint32 PrepMaxKnown = 16;
inline constexpr uint32 PrepMaxMembers = 4;
inline constexpr uint32 PrepMaxSuperseded = 256;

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

struct PrepSuperseded {
    AssetId asset;
    ContentHash cookKey{};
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

    Result<void> SetPriority(AssetPrepareHandle handle, LoadPriority priority) noexcept override {
        if (!Valid(handle)) {
            ++contractViolations;
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (priorityError != ErrorCode::None) {
            return Result<void>::Failure(priorityError);
        }

        ++priorityChanges;
        lastPriority = priority;
        return Result<void>::Success();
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

    Result<void> ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept override {
        ++lists;
        return primary != 0 && scene->EntryOf(primary).type == type
                   ? out.TryPushBack(FixedId(primary))
                   : Result<void>::Success();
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

    Result<void> HoldSuperseded(Span<const CookedManifestEntry* const> entries) noexcept override {
        if (failHold != ErrorCode::None) {
            return Result<void>::Failure(failHold);
        }

        for (const CookedManifestEntry* entry : entries) {
            if (heldCount == PrepMaxSuperseded) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            held[heldCount++] = PrepSuperseded{entry->asset, entry->cookKey};
        }

        return Result<void>::Success();
    }

    // 붙든 적 없는 판을 놓으면 계약 위반으로 센다.
    void ReleaseSuperseded(AssetId asset, const ContentHash& cookKey) noexcept override {
        for (uint32 index = 0; index < heldCount; ++index) {
            if (held[index].asset == asset && held[index].cookKey == cookKey) {
                held[index] = held[--heldCount];
                return;
            }
        }

        ++contractViolations;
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
    mutable uint32 lists = 0;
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
    // 기록 실패의 원인을 준비자가 이미 로그로 남겼다고 적는다(22.11절).
    bool reportFailures = false;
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
    // SetPriority가 성공한 횟수와, None이 아니면 SetPriority가 돌려줄 오류다.
    uint32 priorityChanges = 0;
    ErrorCode priorityError = ErrorCode::None;
    uint32 begins = 0;
    uint32 releases = 0;
    uint32 recordsMade = 0;
    uint32 pumps = 0;
    uint32 cookPumps = 0;
    uint32 deferrals = 0;
    uint32 pathKeyHits = 0;
    uint32 pathKeyMisses = 0;
    uint32 live = 0;
    // 붙들고 있는 지난 판이다. failHold면 붙들기가 그 오류로 실패한다.
    PrepSuperseded held[PrepMaxSuperseded] = {};
    uint32 heldCount = 0;
    ErrorCode failHold = ErrorCode::None;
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
        diagnostic.reported = reportFailures;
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

} // namespace rocks::asset_test
