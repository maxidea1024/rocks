#include "EditorAssetSourceImpl.h"
#include "EditorCookRecord.h"

#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookPassScope.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRun.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/DerivedGeneratorScope.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

// 소스 쿠킹 한 번이다(Docs/Design/AssetSystem 22.4절 5 "쿠킹 한 번"·"AS5d2b 쿠킹 세부").
// 넘기기(Game — 쿠킹 1단계), 일(준비 쪽 — 2–5·OnPrepared·CloseOpened), 거두기(Game — 기록·누계·
// 로그)로 나눈다(22.4.2 9 AS5f3a).
namespace rocks {

namespace {

// Info 로그의 ms 환산이다.
inline constexpr uint64 EditorCookNanosecondsPerMillisecond = 1'000'000;

// handle 하나만 실패로 둔다(쿠킹 1단계 — asset = 그 에셋).
void FailEditorCookHandle(EditorPrepareHandleSlot& slot, ErrorCode error,
                          AssetDiagnosticCode code) noexcept {
    slot.error = error;
    slot.diagnostic = AssetDiagnostic{};
    slot.diagnostic.code = code;
    slot.diagnostic.error = error;
    slot.diagnostic.asset = slot.asset;
}

// 일 결과를 실패로 둔다(기록 전체의 실패 — 거두기가 기록에 옮긴다). 취소가 아니면 부르기 전에
// 원인을 로그로 남긴다 — 진단에 그렇게 적으므로 AssetManager와 그 위는 다시 남기지 않는다(22.11절).
void FailEditorJob(EditorPrepareJob& job, ErrorCode error, AssetDiagnosticCode code, AssetId asset,
                   AssetId related) noexcept {
    job.state = EditorPrepareRecordState::Failed;
    job.error = error;
    job.diagnostic = AssetDiagnostic{};
    job.diagnostic.code = code;
    job.diagnostic.error = error;
    job.diagnostic.asset = asset;
    job.diagnostic.related = related;
    job.diagnostic.reported = error != ErrorCode::None && error != ErrorCode::Cancelled;
}

// 기록 전체를 실패로 둔다. 부르기 전에 원인을 로그로 남긴다.
void FailEditorCookRecord(EditorPrepareRecord& record, ErrorCode error, AssetDiagnosticCode code,
                          AssetId asset, AssetId related) noexcept {
    record.state = EditorPrepareRecordState::Failed;
    record.error = error;
    record.diagnostic = AssetDiagnostic{};
    record.diagnostic.code = code;
    record.diagnostic.error = error;
    record.diagnostic.asset = asset;
    record.diagnostic.related = related;
    record.diagnostic.reported = true;
}

// diagnostics의 경고·오류를 로그로 남기고(쿠킹 7) 가장 앞(CookDiagnosticBefore 순) 오류 진단을
// first에 고른다. 원인을 찾은 곳이 이미 Error를 남긴 진단은 Info다(22.11절 EPS23).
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

        if (diagnostic.reported) {
            Log::Info(detail::LogEditorAssetSource,
                      "Editor source preparation of {Root}: {Code} {Asset} {Related}: {Error}",
                      root, AssetDiagnosticName(diagnostic.code), diagnostic.asset,
                      diagnostic.related, ErrorCodeName(diagnostic.error));
        } else {
            Log::Error(detail::LogEditorAssetSource,
                       "Editor source preparation of {Root}: {Code} {Asset} {Related}: {Error}",
                       root, AssetDiagnosticName(diagnostic.code), diagnostic.asset,
                       diagnostic.related, ErrorCodeName(diagnostic.error));
        }

        if (first == nullptr || CookDiagnosticBefore(diagnostic, *first)) {
            first = &diagnostic;
        }
    }
}

// 오류 진단으로 일 결과를 실패로 둔다(error 칸이 None이면 InvalidArgument — 이 설정으로 준비할
// 수 없음).
void FailEditorJobDiagnostic(EditorPrepareJob& job, const CookDiagnostic& diagnostic) noexcept {
    const ErrorCode error =
        diagnostic.error != ErrorCode::None ? diagnostic.error : ErrorCode::InvalidArgument;
    FailEditorJob(job, error, diagnostic.code, diagnostic.asset, diagnostic.related);
}

bool EditorCookTargetHas(const CookTargetSet& targets, AssetId asset) noexcept {
    const Span<const CookTarget> view = targets.targets.View();
    const usize at =
        algo::LowerBound(view, asset, [](const CookTarget& left, AssetId key) noexcept {
            return GuidLess(left.id.value, key.value);
        });
    return at < view.Size() && view[at].id == asset;
}

// 쿠킹 1단계: 기록에 붙은 handle의 에셋을 뿌리로 모은다. 이미 실패한 handle(거둔 미리보기 사본의
// Cancelled — 22.10절 EPS22)은 건너뛴다. 색인에 없거나 같은 id 파일이 둘이거나
// EditorOnly 클래스가 된 에셋의 handle만 실패로 둔다. 오류: 그 밖의 조회 오류, 할당 실패.
Result<void> CollectEditorCookRoots(EditorAssetSource::Impl& impl, uint32 recordIndex,
                                    Array<AssetId>& ids) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    for (EditorPrepareHandleSlot& slot : impl.handles) {
        if (!slot.live || slot.record != recordIndex || slot.error != ErrorCode::None) {
            continue;
        }

        auto found = detail::FindEditorSourceEntry(impl, slot.asset);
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

        auto editorOnly = IsCookEditorOnlyType(*config.types, found.Value().entry->type);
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

// 일의 쿠킹 2–5단계다(준비 쪽 — 기록 테이블·handle 테이블·누계는 만지지 않는다). 기록 단위 실패는
// 일 결과에 적고 Success다. 오류는 함수 오류(IO·할당 등 — 호출자가 결과를 그 오류로 Failed로
// 둔다)다. listener가 있으면 OnPrepared packages 포인터 배열 용량을 결과가 Cooked가 되기 전에
// 잡는다(22.4.1 — 잡지 못하면 기록 실패). 쿠킹 기록(record·verified)과 기록 파일은 여기서 바꾼다.
Result<void> RunEditorCook(EditorAssetSource::Impl& impl) noexcept {
    Allocator& allocator = impl.allocator;
    const EditorAssetSourceConfig& config = impl.config;
    EditorPrepareJob& job = impl.job;
    // 2. 대상·키.
    CookTargetRequest targetRequest;
    targetRequest.mode = CookTargetMode::EditorSource;
    targetRequest.index = impl.cookIndex;
    targetRequest.types = config.types;
    targetRequest.settings = &impl.settings;
    targetRequest.engineContent = config.engineContent;
    // 파생 에셋은 경로로 찾을 수 없으므로 id로 준다(24.5절).
    targetRequest.assets = job.rootIds.View();
    // 프로파일별 의존 제외(AssetSystem 10.2절 "IG1c1 개정" — 소스는 호스트 프로파일로 쿠킹한다).
    targetRequest.processors = config.processors;
    targetRequest.profile = &impl.profile;
    CookTargetSet targets(allocator);
    if (auto computed = ComputeCookTargets(allocator, targetRequest, targets); !computed) {
        return computed;
    }

    job.targets = targets.targets.Size();
    // 해시 돌려주기의 대상 id다(Thread만 — Inline은 셸 색인이 곧 쿠킹 쪽 색인, 22.4.2 9 AS5f3c).
    if (detail::EditorPrepareThreaded(impl)) {
        if (auto reserved = job.targetIds.TryReserve(targets.targets.Size()); !reserved) {
            return reserved;
        }

        for (const CookTarget& target : targets.targets) {
            (void)job.targetIds.TryPushBack(target.id);
        }
    }

    CookKeyRequest keyRequest;
    keyRequest.index = impl.cookIndex;
    keyRequest.files = config.files;
    keyRequest.types = config.types;
    keyRequest.processors = config.processors;
    keyRequest.targets = &targets;
    keyRequest.profile = &impl.profile;
    keyRequest.profileSettings = impl.header.profileSettings;
    keyRequest.projectGeneration = config.nuggets->ProjectGeneration();
    keyRequest.cookerVersion = impl.header.cookerVersion;
    keyRequest.classDefaults = &impl.classDefaults;
    keyRequest.typeTable = &job.typeTable;
    CookKeySet keys(allocator);
    if (auto computed = ComputeCookKeys(allocator, keyRequest, keys); !computed) {
        return computed;
    }

    const CookDiagnostic* first = nullptr;
    LogEditorCookDiagnostics(job.root, targets.diagnostics.View(), first);
    LogEditorCookDiagnostics(job.root, keys.diagnostics.View(), first);
    if (first != nullptr) {
        FailEditorJobDiagnostic(job, *first);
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
        const AssetIndexEntry& entry = *impl.cookIndex->FindById(target.id).Value();
        if (auto reused = publisher.Reuse(*reuse.entries[at], target, entry.path.View()); !reused) {
            return reused;
        }

        // 실패해도 그때까지의 수다(Describe).
        ++job.reused;
    }

    CookRunRequest runRequest;
    runRequest.index = impl.cookIndex;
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
    runRequest.cancel = &job.cancel;
    CookRunResult run(allocator);
    Result<void> cooked = CookPackages(allocator, runRequest, run);
    job.cooked = run.cooked;
    if (!cooked) {
        // 앞에서 실패한 에셋의 원인은 함수 오류(할당 등)와 다르므로 버리지 않는다. 놓여 취소된 일은
        // 볼 사람이 없다.
        if (cooked.Error() != ErrorCode::Cancelled) {
            LogEditorCookDiagnostics(job.root, run.diagnostics.View(), first);
        }

        return cooked;
    }

    LogEditorCookDiagnostics(job.root, run.diagnostics.View(), first);
    LogEditorCookDiagnostics(job.root, publisher.Diagnostics(), first);
    if (first != nullptr) {
        FailEditorJobDiagnostic(job, *first);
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
                       job.root, entry.asset, dependency.asset);
            FailEditorJob(job, ErrorCode::NotFound, AssetDiagnosticCode::MissingDependency,
                          entry.asset, dependency.asset);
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

    if (!job.listeners.IsEmpty()) {
        if (auto reserved = job.prepared.TryReserve(published.Size()); !reserved) {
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
    job.entries = Move(results);
    job.state = EditorPrepareRecordState::Cooked;
    return Result<void>::Success();
}

// Cooked가 된 일의 OnPrepared를 부른다(닫기 전 — 22.4.1). prepared 용량은 RunEditorCook이 결과
// 항목 수만큼 잡았다(할당 없음).
void NotifyEditorJobPrepared(EditorAssetSource::Impl& impl) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    EditorPrepareJob& job = impl.job;
    Array<const CookedManifestEntry*>& prepared = job.prepared;
    prepared.Clear();
    for (const CookedManifestEntry& entry : job.entries) {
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
    request.index = impl.cookIndex;
    detail::NotifyEditorPrepared(impl, job.listeners.View(), request);
}

// 소스를 고장 상태로 둔다(쿠킹 6 — 열린 옛 판이 남아 이후 쿠킹이 낡은 판을 쓸 수 있다). 남은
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

// 원천의 타입을 맞춘다(ScriptRuntime 54.6절 11b-D2): 갱신하는 쪽이 있으면 부르고, 타입이 바뀌었으면
// 클래스 기본값 표를 다시 만든다. 준비 스레드가 쉬고 원천 집합이 비어 있을 때만 부른다.
Result<void> UpdateEditorSourceTypes(EditorAssetSource::Impl& impl) noexcept {
    if (impl.config.typeUpdater == nullptr) {
        return Result<void>::Success();
    }

    const uint64 prepareThread =
        detail::EditorPrepareThreaded(impl) ? impl.worker.threadId : platform::CurrentThreadId();
    const Result<bool> updated =
        impl.config.typeUpdater->UpdateTypes(*impl.cookIndex, prepareThread);
    // 실패해도 타입은 바뀌었을 수 있다.
    impl.classDefaultsStale = impl.classDefaultsStale || !updated || updated.Value();
    if (!updated) {
        return Result<void>::Failure(updated.Error());
    }

    if (impl.classDefaultsStale) {
        if (auto built =
                BuildCookClassDefaults(impl.allocator, *impl.config.types, impl.classDefaults);
            !built) {
            return built;
        }

        impl.classDefaultsStale = false;
    }

    return Result<void>::Success();
}

// 일 칸을 기록 하나로 채운다(넘기기 — Game, 쿠킹 1단계는 셸 색인). 준비 쪽에 넘길 일이면 기록에
// cooking을 세우고 true다. 뿌리가 없거나 1단계가 함수 오류면 결과를 Failed로 적고 false다(그
// 자리에서 거둔다 — 22.4.2 9).
bool PrepareEditorJob(EditorAssetSource::Impl& impl, uint32 recordIndex) noexcept {
    EditorPrepareJob& job = impl.job;
    if (job.active) {
        // 일 칸은 하나다 — 겹치면 넘기기·거두기 순서가 깨진 것이다(22.4.2 9).
        platform::Fatal("EditorAssetSource started a preparation while another is active");
    }

    EditorPrepareRecord& record = impl.records[recordIndex];
    job.active = true;
    job.record = recordIndex;
    job.root = record.root;
    job.rootIds.Clear();
    job.listeners.Clear();
    job.cancel.Store<platform::MemoryOrder::Release>(false);
    job.state = EditorPrepareRecordState::Pending;
    job.error = ErrorCode::None;
    job.diagnostic = AssetDiagnostic{};
    job.entries.Clear();
    job.targetIds.Clear();
    job.targets = 0;
    job.cooked = 0;
    job.reused = 0;
    job.finished = 0;
    job.listenerNanoseconds = 0;
    job.closeError = ErrorCode::None;
    job.started = detail::EditorSourceNow(impl);
    // 1. 파생 에셋을 지금 색인에 맞추고 뿌리를 모은다.
    Result<void> collected = impl.derived.Refresh();
    if (collected) {
        collected = CollectEditorCookRoots(impl, recordIndex, job.rootIds);
        detail::LogEditorHandleFailures(impl, recordIndex);
    }

    if (!collected) {
        Log::Error(detail::LogEditorAssetSource,
                   "Editor source preparation of {Root} failed: {Error}", job.root,
                   ErrorCodeName(collected.Error()));
        FailEditorJob(job, collected.Error(), AssetDiagnosticCode::None, job.root, {});
        return false;
    }

    if (job.rootIds.IsEmpty()) {
        // handle마다 실패가 있다(기록 실패는 비어 있다).
        FailEditorJob(job, ErrorCode::None, AssetDiagnosticCode::None, {}, {});
        return false;
    }

    // 스냅숏(Thread): 셸 색인이나 파생 항목, 편집본이 바뀌었으면 넘기기 전에 다시 만든다. 준비
    // 스레드가 쉬고 소스 집합은 CloseOpened 뒤라 스냅숏 항목을 쥐지 않는다(22.4.2 4, 22.10절).
    // 실패하면 옛 스냅숏으로 쿠킹하지 않고 그 기록이 실패다.
    if (detail::EditorPrepareThreaded(impl)) {
        if (auto refreshed = detail::RefreshEditorSnapshot(impl); !refreshed) {
            Log::Error(detail::LogEditorAssetSource,
                       "Editor source preparation of {Root} failed: {Error}", job.root,
                       ErrorCodeName(refreshed.Error()));
            FailEditorJob(job, refreshed.Error(), AssetDiagnosticCode::None, job.root, {});
            return false;
        }
    }

    // 타입과 타입 표 지문이다(스냅숏 뒤 — 타입을 맞추는 쪽이 쿠킹할 색인을 읽는다). 지문은 Game이
    // 구해 넘긴다(TypeRegistry 전체 목록은 소유 스레드 전용 — 22.4.2 2).
    const Result<void> typed = UpdateEditorSourceTypes(impl);
    auto typeTable = typed ? HashTypeTable(impl.allocator, *impl.config.types)
                           : Result<ContentHash>::Failure(typed.Error());
    if (!typeTable) {
        Log::Error(detail::LogEditorAssetSource,
                   "Editor source preparation of {Root} failed: {Error}", job.root,
                   ErrorCodeName(typeTable.Error()));
        FailEditorJob(job, typeTable.Error(), AssetDiagnosticCode::None, job.root, {});
        return false;
    }

    job.typeTable = typeTable.Value();
    // 용량은 AddListener가 잡았다(listener는 첫 client 전에만 더해진다).
    for (const uint32 slot : impl.listenerOrder) {
        (void)job.listeners.TryPushBack(impl.listeners[slot].listener);
    }

    record.cooking = true;
    return true;
}

// 일 본문이다(detail::RunEditorJob). 놓여 취소된 쿠킹은 Error를 찍지 않는다(사용자가 놓은 정상
// 동작 — 거두기가 Info로 남긴다).
void PerformEditorJob(EditorAssetSource::Impl& impl) noexcept {
    EditorPrepareJob& job = impl.job;
    // 쿠킹 pass는 OnPrepared까지다(지형 14.6.1절): listener가 셰이더 묶음을 이 일의 cookKey로 다시
    // 만들 수 있다.
    CookPassScope pass(*impl.config.processors);
    // listener가 파생 머티리얼을 열 수도 있으므로 아래의 닫기까지 건다(24.6절).
    const DerivedGeneratorScope generators(*impl.packages,
                                           impl.config.processors->DerivedGenerators());
    Result<void> ran = pass.Begin();
    if (ran) {
        ran = RunEditorCook(impl);
    }

    if (!ran) {
        const bool cancelled = ran.Error() == ErrorCode::Cancelled &&
                               job.cancel.Load<platform::MemoryOrder::Acquire>();
        if (!cancelled) {
            Log::Error(detail::LogEditorAssetSource,
                       "Editor source preparation of {Root} failed: {Error}", job.root,
                       ErrorCodeName(ran.Error()));
        }

        FailEditorJob(job, ran.Error(), AssetDiagnosticCode::None, job.root, {});
    }

    // listener 시간은 쿠킹 시간과 따로 잰다(OnPrepared가 셰이더 묶음을 만들면 길다).
    if (job.state == EditorPrepareRecordState::Cooked && !job.listeners.IsEmpty()) {
        const uint64 notified = detail::EditorSourceNow(impl);
        NotifyEditorJobPrepared(impl);
        job.listenerNanoseconds = detail::EditorSourceNow(impl) - notified;
    }

    // 소스 집합은 쿠킹 밖에서 패키지를 열지 않는다 — 빈 목록이면 이번에 연 것 전부다.
    const Result<void> closed = impl.packages->CloseOpened(Span<const AssetId>());
    job.closeError = closed ? ErrorCode::None : closed.Error();
    // 이 집합은 만든 스레드에서만 회수할 수 있다. 일마다 원본을 다시 열므로 끝날 때마다 거둔다
    // (AssetSystem 7.1절 30). 실패하면 다음 일이 다시 거둔다.
    if (auto reclaimed = impl.packages->ReclaimAll(); !reclaimed) {
        Log::Warning(detail::LogEditorAssetSource,
                     "The memory of the packages read for {Root} could not be reclaimed ({Error})",
                     job.root, ErrorCodeName(reclaimed.Error()));
    }

    job.finished = detail::EditorSourceNow(impl);
}

// 편집본으로 쿠킹한 id를 ids에서 뺀다(줄이기라 할당하지 않는다).
void RemoveEditedTargets(const EditedCopyFileSystem& files, Array<AssetId>& ids) noexcept {
    for (const EditedCopyFileSystem::Row& row : files.Rows()) {
        for (usize at = 0; at < ids.Size(); ++at) {
            if (ids[at] == row.asset) {
                (void)ids.TryRemoveAt(at);
                break;
            }
        }
    }
}

// 거두기 본문이다(Game): 결과를 기록에 옮기고(놓인 기록이면 버리고 칸을 놓는다) 누계·로그를 한다.
// 오류는 닫기 오류뿐이다(소스 고장 상태).
Result<void> ApplyEditorJob(EditorAssetSource::Impl& impl) noexcept {
    EditorPrepareJob& job = impl.job;
    EditorPrepareRecord& record = impl.records[job.record];
    const bool abandoned = record.abandoned;
    job.active = false;
    record.cooking = false;
    // 해시 돌려주기(Thread — 22.4.2 4·9): 준비 스레드가 스냅숏에 계산한 해시를 셸 색인에 옮긴다.
    // 해시는 크기·수정 시각과 함께 가므로 버린 일·Failed 일도 맞다. 준비 스레드는 쉬고 있다.
    // 편집본의 해시는 셸 색인(저장된 파일)의 것이 아니므로 뺀다(22.10절).
    if (detail::EditorPrepareThreaded(impl)) {
        RemoveEditedTargets(*impl.editedFiles, job.targetIds);

        impl.config.index->AdoptContentHashes(*impl.snapshot, job.targetIds.View());
    }

    EditorAssetSourceStats& totals = impl.totals;
    ++totals.preparations;
    totals.cookedPackages += job.cooked;
    totals.reusedPackages += job.reused;
    totals.lastRoot = job.root;
    totals.lastTargets = job.targets;
    totals.lastCooked = job.cooked;
    totals.lastReused = job.reused;
    totals.lastNanoseconds = job.finished - job.started - job.listenerNanoseconds;
    totals.lastListenerNanoseconds = job.listenerNanoseconds;
    totals.listenerNanoseconds += job.listenerNanoseconds;
    if (abandoned) {
        // 붙은 handle이 모두 놓였다 — 결과를 버리고 칸을 놓는다(빈 칸 목록 용량은 Begin이 잡았다).
        ++totals.cancelledPreparations;
        record = EditorPrepareRecord(impl.allocator);
        (void)impl.freeRecords.TryPushBack(job.record);
    } else if (job.state == EditorPrepareRecordState::Cooked) {
        record.entries = Move(job.entries);
        record.state = EditorPrepareRecordState::Cooked;
        record.cookSequence = impl.nextCookSequence++;
    } else {
        record.state = EditorPrepareRecordState::Failed;
        record.error = job.error;
        record.diagnostic = job.diagnostic;
    }

    if (job.closeError != ErrorCode::None) {
        BreakEditorSource(impl, job.closeError);
        return Result<void>::Failure(job.closeError);
    }

    if (abandoned) {
        Log::Info(detail::LogEditorAssetSource, "Preparation of {Root} cancelled", job.root);
        return Result<void>::Success();
    }

    if (job.listeners.IsEmpty()) {
        Log::Info(detail::LogEditorAssetSource,
                  "Prepared {Root}: {Targets} assets, {Cooked} cooked, {Reused} reused, {Ms} ms",
                  job.root, job.targets, job.cooked, job.reused,
                  totals.lastNanoseconds / EditorCookNanosecondsPerMillisecond);
        return Result<void>::Success();
    }

    Log::Info(detail::LogEditorAssetSource,
              "Prepared {Root}: {Targets} assets, {Cooked} cooked, {Reused} reused, {Ms} ms, "
              "listeners {ListenerMs} ms",
              job.root, job.targets, job.cooked, job.reused,
              totals.lastNanoseconds / EditorCookNanosecondsPerMillisecond,
              job.listenerNanoseconds / EditorCookNanosecondsPerMillisecond);
    return Result<void>::Success();
}

// 일을 거둔다(Game — 22.4.2 9 순서). 끝에 일 칸의 결과 항목·OnPrepared 포인터를 비워 다음 일까지
// 메모리를 쥐지 않는다(놓인 일의 결과도 여기서 놓인다).
Result<void> HarvestEditorJob(EditorAssetSource::Impl& impl) noexcept {
    Result<void> applied = ApplyEditorJob(impl);
    impl.job.entries.Clear();
    impl.job.prepared.Clear();
    impl.job.targetIds.Clear();
    return applied;
}

} // namespace

namespace detail {

void RunEditorJob(EditorAssetSource::Impl& impl) noexcept {
    PerformEditorJob(impl);
}

Result<void> HarvestDoneEditorJob(EditorAssetSource::Impl& impl) noexcept {
    if (!impl.job.active || !EditorJobDone(impl)) {
        return Result<void>::Success();
    }

    return HarvestEditorJob(impl);
}

Result<void> FinishEditorJob(EditorAssetSource::Impl& impl) noexcept {
    if (!impl.job.active) {
        return Result<void>::Success();
    }

    WaitEditorJob(impl);
    return HarvestEditorJob(impl);
}

Result<void> CookEditorRecord(EditorAssetSource::Impl& impl, uint32 recordIndex) noexcept {
    // 다른 기록의 일이 있으면 먼저 끝을 기다려 거둔다(22.4.2 5 — 그 거두기가 고장 상태를 만들면 이
    // 기록도 Failed가 되어 넘기지 않는다).
    if (auto finished = FinishEditorJob(impl); !finished) {
        return finished;
    }

    if (PrepareEditorJob(impl, recordIndex)) {
        StartEditorJob(impl);
        WaitEditorJob(impl);
    } else {
        impl.job.finished = EditorSourceNow(impl);
    }

    return HarvestEditorJob(impl);
}

void AbandonEditorRecord(EditorAssetSource::Impl& impl, EditorPrepareRecord& record) noexcept {
    record.abandoned = true;
    impl.job.cancel.Store<platform::MemoryOrder::Release>(true);
}

Result<void> TickEditorSource(EditorAssetSource::Impl& impl) noexcept {
    // 1. 끝난 일을 먼저 거둔다(닫기 오류면 고장 상태와 그 오류).
    if (auto harvested = HarvestDoneEditorJob(impl); !harvested) {
        return harvested;
    }

    if (impl.broken != ErrorCode::None) {
        return Result<void>::Failure(impl.broken);
    }

    // 일은 한 번에 하나다 — 아직 있으면 넘기지 않고 돌아온다.
    if (impl.job.active) {
        return Result<void>::Success();
    }

    const EditorPrepareRecord* best = nullptr;
    uint32 index = 0;
    for (usize at = 0; at < impl.records.Size(); ++at) {
        const EditorPrepareRecord& record = impl.records[at];
        if (!record.live || record.state != EditorPrepareRecordState::Pending || record.cooking) {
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

    if (!PrepareEditorJob(impl, index)) {
        impl.job.finished = EditorSourceNow(impl);
        return HarvestEditorJob(impl);
    }

    // Thread는 넘기고 돌아온다(완료는 다음 Tick·Pump가 거둔다). Inline은 그 자리에서 했다.
    StartEditorJob(impl);
    if (EditorPrepareThreaded(impl)) {
        return Result<void>::Success();
    }

    return HarvestEditorJob(impl);
}

} // namespace detail

} // namespace rocks
