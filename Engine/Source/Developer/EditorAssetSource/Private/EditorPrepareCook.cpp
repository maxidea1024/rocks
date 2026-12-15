#include "EditorAssetSourceImpl.h"
#include "EditorCookRecord.h"

#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRun.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetNugget/NuggetCache.h>
#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Move.h>
#include <Platform/Clock.h>

// 원천 쿠킹 한 번이다(Docs/Design/AssetSystem 22.4절 5 "쿠킹 한 번"·"AS5d2b 쿠킹 세부").
namespace rocks {

namespace {

// Info 로그의 ms 환산이다.
inline constexpr uint64 EditorCookNanosecondsPerMillisecond = 1'000'000;

// 쿠킹 한 번의 수다(Describe 마지막 준비·누계).
struct EditorCookCounts {
    usize targets = 0;
    uint64 cooked = 0;
    uint64 reused = 0;
};

uint64 EditorCookNow(const EditorAssetSource::Impl& impl) noexcept {
    return impl.config.clock != nullptr ? impl.config.clock(impl.config.clockContext)
                                        : platform::MonotonicNanoseconds();
}

// handle 하나만 실패로 둔다(쿠킹 1단계 — asset = 그 에셋).
void FailEditorCookHandle(EditorPrepareHandleSlot& slot, ErrorCode error,
                          AssetDiagnosticCode code) noexcept {
    slot.error = error;
    slot.diagnostic = AssetDiagnostic{};
    slot.diagnostic.code = code;
    slot.diagnostic.error = error;
    slot.diagnostic.asset = slot.asset;
}

// 기록 전체를 실패로 둔다.
void FailEditorCookRecord(EditorPrepareRecord& record, ErrorCode error, AssetDiagnosticCode code,
                          AssetId asset, AssetId related) noexcept {
    record.state = EditorPrepareRecordState::Failed;
    record.error = error;
    record.diagnostic = AssetDiagnostic{};
    record.diagnostic.code = code;
    record.diagnostic.error = error;
    record.diagnostic.asset = asset;
    record.diagnostic.related = related;
}

// diagnostics의 경고·오류를 로그로 남기고(쿠킹 7) 가장 앞(CookDiagnosticBefore 순) 오류 진단을
// first에 고른다.
void LogEditorCookDiagnostics(AssetId root, Span<const CookDiagnostic> diagnostics,
                              const CookDiagnostic*& first) noexcept {
    for (const CookDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.warning) {
            Log::Warning(detail::LogEditorAssetSource,
                         "Editor source preparation of {Root}: {Code} {Asset} {Related}: {Error}",
                         root, AssetDiagnosticName(diagnostic.code), diagnostic.asset,
                         diagnostic.related, ErrorCodeName(diagnostic.error));
            continue;
        }

        Log::Error(detail::LogEditorAssetSource,
                   "Editor source preparation of {Root}: {Code} {Asset} {Related}: {Error}", root,
                   AssetDiagnosticName(diagnostic.code), diagnostic.asset, diagnostic.related,
                   ErrorCodeName(diagnostic.error));
        if (first == nullptr || CookDiagnosticBefore(diagnostic, *first)) {
            first = &diagnostic;
        }
    }
}

// 오류 진단으로 기록을 실패로 둔다(error 칸이 None이면 InvalidArgument — 이 설정으로 준비할 수
// 없음).
void FailEditorCookDiagnostic(EditorPrepareRecord& record,
                              const CookDiagnostic& diagnostic) noexcept {
    const ErrorCode error =
        diagnostic.error != ErrorCode::None ? diagnostic.error : ErrorCode::InvalidArgument;
    FailEditorCookRecord(record, error, diagnostic.code, diagnostic.asset, diagnostic.related);
}

bool EditorCookTargetHas(const CookTargetSet& targets, AssetId asset) noexcept {
    const Span<const CookTarget> view = targets.targets.View();
    const usize at =
        algo::LowerBound(view, asset, [](const CookTarget& left, AssetId key) noexcept {
            return GuidLess(left.id.value, key.value);
        });
    return at < view.Size() && view[at].id == asset;
}

// 쿠킹 1단계: 기록에 붙은 handle의 에셋을 뿌리로 모은다. 색인에 없거나 같은 id 파일이 둘이거나
// EditorOnly 클래스가 된 에셋의 handle만 실패로 둔다. 오류: 그 밖의 조회 오류, 할당 실패.
Result<void> CollectEditorCookRoots(EditorAssetSource::Impl& impl, uint32 recordIndex,
                                    Array<AssetId>& ids, Array<StringView>& paths) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    for (EditorPrepareHandleSlot& slot : impl.handles) {
        if (!slot.live || slot.record != recordIndex) {
            continue;
        }

        auto found = config.index->FindById(slot.asset);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound) {
                FailEditorCookHandle(slot, ErrorCode::NotFound, AssetDiagnosticCode::MissingFile);
                continue;
            }

            if (found.Error() == ErrorCode::AlreadyExists) {
                FailEditorCookHandle(slot, ErrorCode::AlreadyExists,
                                     AssetDiagnosticCode::DuplicateAssetId);
                continue;
            }

            return Result<void>::Failure(found.Error());
        }

        auto editorOnly = IsCookEditorOnlyType(*config.types, found.Value()->type);
        if (!editorOnly) {
            return Result<void>::Failure(editorOnly.Error());
        }

        if (editorOnly.Value()) {
            FailEditorCookHandle(slot, ErrorCode::InvalidArgument,
                                 AssetDiagnosticCode::NeverCookReferenced);
            continue;
        }

        bool seen = false;
        for (const AssetId id : ids) {
            seen = seen || id == slot.asset;
        }

        if (seen) {
            continue;
        }

        if (auto pushed = ids.TryPushBack(slot.asset); !pushed) {
            return pushed;
        }

        if (auto pushed = paths.TryPushBack(found.Value()->path.View()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 기록 파일을 쓴다. 실패는 Warning 로그다(기록은 캐시다 — 다음 세션이 다시 쿠킹한다).
void WriteEditorCookRecordFile(EditorAssetSource::Impl& impl,
                               const CookedManifest& record) noexcept {
    Array<uint8> bytes(impl.allocator);
    Result<void> written = WriteCookedManifest(impl.allocator, record, bytes);
    if (written) {
        auto placed = WriteFileAtomically(*impl.config.files, impl.allocator, impl.root.View(),
                                          EditorCookRecordFileName, bytes.View());
        written = placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
    }

    if (!written) {
        Log::Warning(detail::LogEditorAssetSource,
                     "Editor cook record {Path}/{Name} could not be written: {Error}",
                     impl.root.View(), EditorCookRecordFileName, ErrorCodeName(written.Error()));
    }
}

// 쿠킹 1–5단계다. 기록·handle 단위 실패는 표에 적고 Success다. 오류는 함수 오류(IO·할당 등 —
// 호출자가 기록을 그 오류로 Failed로 둔다)다. listener가 있으면 OnPrepared packages 포인터 배열
// 용량을 기록이 Cooked가 되기 전에 prepared에 잡는다(22.4.1 — 잡지 못하면 기록 실패).
Result<void> RunEditorCook(EditorAssetSource::Impl& impl, uint32 recordIndex,
                           EditorCookCounts& counts,
                           Array<const CookedManifestEntry*>& prepared) noexcept {
    Allocator& allocator = impl.allocator;
    const EditorAssetSourceConfig& config = impl.config;
    EditorPrepareRecord& record = impl.records[recordIndex];
    // 1. 뿌리.
    Array<AssetId> rootIds(allocator);
    Array<StringView> rootPaths(allocator);
    if (auto collected = CollectEditorCookRoots(impl, recordIndex, rootIds, rootPaths);
        !collected) {
        return collected;
    }

    if (rootPaths.IsEmpty()) {
        // handle마다 실패가 있다(기록 실패는 비어 있다).
        FailEditorCookRecord(record, ErrorCode::None, AssetDiagnosticCode::None, {}, {});
        return Result<void>::Success();
    }

    // 2. 대상·키.
    CookTargetRequest targetRequest;
    targetRequest.mode = CookTargetMode::EditorSource;
    targetRequest.index = config.index;
    targetRequest.types = config.types;
    targetRequest.settings = &impl.settings;
    targetRequest.engineContent = config.engineContent;
    targetRequest.paths = rootPaths.View();
    CookTargetSet targets(allocator);
    if (auto computed = ComputeCookTargets(allocator, targetRequest, targets); !computed) {
        return computed;
    }

    counts.targets = targets.targets.Size();
    CookKeyRequest keyRequest;
    keyRequest.index = config.index;
    keyRequest.files = config.files;
    keyRequest.types = config.types;
    keyRequest.processors = config.processors;
    keyRequest.targets = &targets;
    keyRequest.profileSettings = impl.header.profileSettings;
    keyRequest.projectGeneration = config.nuggets->ProjectGeneration();
    keyRequest.cookerVersion = impl.header.cookerVersion;
    keyRequest.classDefaults = &impl.classDefaults;
    CookKeySet keys(allocator);
    if (auto computed = ComputeCookKeys(allocator, keyRequest, keys); !computed) {
        return computed;
    }

    const CookDiagnostic* first = nullptr;
    LogEditorCookDiagnostics(record.root, targets.diagnostics.View(), first);
    LogEditorCookDiagnostics(record.root, keys.diagnostics.View(), first);
    if (first != nullptr) {
        FailEditorCookDiagnostic(record, *first);
        return Result<void>::Success();
    }

    // 3. 재사용·게시·쿠킹(재사용은 verify 쿠킹이 아니므로 늘 판정한다).
    CookReuseRequest reuseRequest;
    reuseRequest.files = config.files;
    reuseRequest.cookedRoot = impl.root.View();
    reuseRequest.existing = &impl.record;
    reuseRequest.targets = &targets;
    reuseRequest.keys = &keys;
    reuseRequest.profileId = impl.header.profileId.View();
    reuseRequest.profileSettings = impl.header.profileSettings;
    reuseRequest.cookerVersion = impl.header.cookerVersion;
    reuseRequest.verified = impl.verified.View();
    CookReusePlan reuse(allocator);
    if (auto planned = PlanCookReuse(allocator, reuseRequest, reuse); !planned) {
        return planned;
    }

    CookPublisher publisher(allocator, detail::EditorPublishConfigOf(impl));
    if (auto begun = publisher.Begin(impl.cookLock); !begun) {
        return begun;
    }

    for (usize at = 0; at < reuse.reuse.Size(); ++at) {
        if (reuse.reuse[at] == 0) {
            continue;
        }

        // 대상은 이 색인의 고유 항목이다(ComputeCookTargets).
        const CookTarget& target = targets.targets[at];
        const AssetIndexEntry& entry = *config.index->FindById(target.id).Value();
        if (auto reused = publisher.Reuse(*reuse.entries[at], target, entry.path.View()); !reused) {
            return reused;
        }

        // 실패해도 그때까지의 수다(Describe).
        ++counts.reused;
    }

    CookRunRequest runRequest;
    runRequest.index = config.index;
    runRequest.packages = impl.packages.Get();
    runRequest.processors = config.processors;
    runRequest.targets = &targets;
    runRequest.keys = &keys;
    runRequest.profile = &impl.profile;
    runRequest.profileSettings = impl.header.profileSettings;
    runRequest.cookerVersion = impl.header.cookerVersion;
    runRequest.maxOpenPackages = config.maxOpenPackages;
    runRequest.reuse = reuse.reuse.View();
    runRequest.nuggets = config.nuggets;
    runRequest.scheduler = config.scheduler;
    runRequest.scratch = config.scratch;
    runRequest.output = &publisher;
    CookRunResult run(allocator);
    Result<void> cooked = CookPackages(allocator, runRequest, run);
    counts.cooked = run.cooked;
    if (!cooked) {
        return cooked;
    }

    LogEditorCookDiagnostics(record.root, run.diagnostics.View(), first);
    LogEditorCookDiagnostics(record.root, publisher.Diagnostics(), first);
    if (first != nullptr) {
        FailEditorCookDiagnostic(record, *first);
        return Result<void>::Success();
    }

    // 4. 색인 낡음: 쿠킹 패키지의 Hard 의존이 대상 밖이면 색인이 디스크 패키지보다 오래됐다.
    for (const CookedManifestEntry& entry : publisher.Entries()) {
        for (const CookedManifestDependency& dependency : entry.dependencies) {
            if (dependency.kind != PackageDependencyKind::Hard ||
                EditorCookTargetHas(targets, dependency.asset)) {
                continue;
            }

            Log::Error(detail::LogEditorAssetSource,
                       "Editor source preparation of {Root} failed: {Asset} depends on {Target} "
                       "outside the closure; the asset index is stale",
                       record.root, entry.asset, dependency.asset);
            FailEditorCookRecord(record, ErrorCode::NotFound,
                                 AssetDiagnosticCode::MissingDependency, entry.asset,
                                 dependency.asset);
            return Result<void>::Success();
        }
    }

    // 5. 결과 항목(id 오름차순)과 기록 병합. 새 배열에 만들고 성공하면 바꾼다.
    const Span<const CookedManifestEntry> published = publisher.Entries();
    Array<CookedManifestEntry> results(allocator);
    if (auto reserved = results.TryReserve(published.Size()); !reserved) {
        return reserved;
    }

    for (const CookedManifestEntry& entry : published) {
        CookedManifestEntry copy(allocator);
        if (auto copied = CopyCookedManifestEntry(entry, copy); !copied) {
            return copied;
        }

        (void)results.TryPushBack(Move(copy));
    }

    if (detail::HasEditorListeners(impl)) {
        if (auto reserved = prepared.TryReserve(published.Size()); !reserved) {
            return reserved;
        }
    }

    algo::Sort(results.View(),
               [](const CookedManifestEntry& left, const CookedManifestEntry& right) noexcept {
                   return GuidLess(left.asset.value, right.asset.value);
               });
    CookedManifest merged(allocator);
    Array<uint8> mergedVerified(allocator);
    auto merge = detail::MergeCookRecord(allocator, impl.record, impl.verified.View(),
                                         results.View(), impl.header, merged, mergedVerified);
    if (!merge) {
        return Result<void>::Failure(merge.Error());
    }

    if (merge.Value() != 0) {
        Log::Info(detail::LogEditorAssetSource, "Editor cook record dropped {Count} stale entries",
                  merge.Value());
    }

    WriteEditorCookRecordFile(impl, merged);
    impl.record = Move(merged);
    impl.verified = Move(mergedVerified);
    record.entries = Move(results);
    record.state = EditorPrepareRecordState::Cooked;
    record.cookSequence = impl.nextCookSequence++;
    return Result<void>::Success();
}

// Cooked가 된 기록의 OnPrepared를 부른다(닫기 전 — 22.4.1). prepared 용량은 RunEditorCook이
// 결과 항목 수만큼 잡았다(할당 없음).
void NotifyEditorRecordPrepared(EditorAssetSource::Impl& impl, const EditorPrepareRecord& record,
                                Array<const CookedManifestEntry*>& prepared) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    prepared.Clear();
    for (const CookedManifestEntry& entry : record.entries) {
        (void)prepared.TryPushBack(&entry);
    }

    CookArtifactRequest request;
    request.allocator = config.scratch != nullptr ? config.scratch : &impl.allocator;
    request.files = config.files;
    request.profile = &impl.profile;
    request.settings = &impl.settings;
    request.cookedRoot = impl.root.View();
    request.nuggets = config.nuggets;
    request.packages = Span<const CookedManifestEntry* const>(prepared.Data(), prepared.Size());
    request.editorPackages = impl.packages.Get();
    request.index = config.index;
    detail::NotifyEditorPrepared(impl, request);
}

// 원천을 고장 상태로 둔다(쿠킹 6 — 열린 옛 판이 남아 이후 쿠킹이 낡은 판을 쓸 수 있다). 남은
// Pending 기록은 모두 그 오류로 Failed다.
void BreakEditorSource(EditorAssetSource::Impl& impl, ErrorCode error) noexcept {
    impl.broken = error;
    Log::Error(detail::LogEditorAssetSource,
               "Editor asset source could not close opened packages: {Error}; the source is "
               "broken",
               ErrorCodeName(error));
    for (EditorPrepareRecord& record : impl.records) {
        if (record.live && record.state == EditorPrepareRecordState::Pending) {
            FailEditorCookRecord(record, error, AssetDiagnosticCode::None, record.root, {});
        }
    }
}

} // namespace

namespace detail {

// 기록 하나를 쿠킹하고(1–5) 원천 집합이 연 패키지를 닫는다(6). 누계를 더한다.
Result<void> CookEditorRecord(EditorAssetSource::Impl& impl, uint32 recordIndex) noexcept {
    const uint64 started = EditorCookNow(impl);
    EditorPrepareRecord& record = impl.records[recordIndex];
    EditorCookCounts counts;
    Array<const CookedManifestEntry*> prepared(impl.allocator);
    if (auto ran = RunEditorCook(impl, recordIndex, counts, prepared); !ran) {
        Log::Error(detail::LogEditorAssetSource,
                   "Editor source preparation of {Root} failed: {Error}", record.root,
                   ErrorCodeName(ran.Error()));
        FailEditorCookRecord(record, ran.Error(), AssetDiagnosticCode::None, record.root, {});
    }

    // listener 시간은 쿠킹 시간과 따로 잰다(OnPrepared가 셰이더 묶음을 만들면 길다).
    uint64 listenerTime = 0;
    if (record.state == EditorPrepareRecordState::Cooked && HasEditorListeners(impl)) {
        const uint64 notified = EditorCookNow(impl);
        NotifyEditorRecordPrepared(impl, record, prepared);
        listenerTime = EditorCookNow(impl) - notified;
    }

    // 원천 집합은 쿠킹 밖에서 패키지를 열지 않는다 — 빈 목록이면 이번에 연 것 전부다.
    Result<void> closed = impl.packages->CloseOpened(Span<const AssetId>());
    EditorAssetSourceStats& totals = impl.totals;
    ++totals.preparations;
    totals.cookedPackages += counts.cooked;
    totals.reusedPackages += counts.reused;
    totals.lastRoot = record.root;
    totals.lastTargets = counts.targets;
    totals.lastCooked = counts.cooked;
    totals.lastReused = counts.reused;
    totals.lastNanoseconds = EditorCookNow(impl) - started - listenerTime;
    totals.lastListenerNanoseconds = listenerTime;
    totals.listenerNanoseconds += listenerTime;
    if (!closed) {
        BreakEditorSource(impl, closed.Error());
        return closed;
    }

    if (!HasEditorListeners(impl)) {
        Log::Info(detail::LogEditorAssetSource,
                  "Prepared {Root}: {Targets} assets, {Cooked} cooked, {Reused} reused, {Ms} ms",
                  record.root, counts.targets, counts.cooked, counts.reused,
                  totals.lastNanoseconds / EditorCookNanosecondsPerMillisecond);
        return Result<void>::Success();
    }

    Log::Info(detail::LogEditorAssetSource,
              "Prepared {Root}: {Targets} assets, {Cooked} cooked, {Reused} reused, {Ms} ms, "
              "listeners {ListenerMs} ms",
              record.root, counts.targets, counts.cooked, counts.reused,
              totals.lastNanoseconds / EditorCookNanosecondsPerMillisecond,
              listenerTime / EditorCookNanosecondsPerMillisecond);
    return Result<void>::Success();
}

Result<void> TickEditorSource(EditorAssetSource::Impl& impl) noexcept {
    if (impl.broken != ErrorCode::None) {
        return Result<void>::Failure(impl.broken);
    }

    const EditorPrepareRecord* best = nullptr;
    uint32 index = 0;
    for (usize at = 0; at < impl.records.Size(); ++at) {
        const EditorPrepareRecord& record = impl.records[at];
        if (!record.live || record.state != EditorPrepareRecordState::Pending) {
            continue;
        }

        const bool higher = best == nullptr || record.priority > best->priority ||
                            (record.priority == best->priority && record.sequence < best->sequence);
        if (higher) {
            best = &record;
            index = static_cast<uint32>(at);
        }
    }

    if (best == nullptr) {
        return Result<void>::Success();
    }

    return CookEditorRecord(impl, index);
}

} // namespace detail

} // namespace rocks
