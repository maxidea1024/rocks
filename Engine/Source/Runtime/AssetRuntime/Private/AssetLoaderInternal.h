#pragma once

#include "PackageInternal.h"

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/HashMap.h>
#include <Core/Function.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ConstructionContext.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>

// 쿠킹 패키지 로더다(Docs/Design/AssetSystem 11.6절). 모든 상태 전이는 소유(Game) 스레드가
// 하고, IO·worker 스레드는 패키지 작업의 버퍼·로드 상태만 만진 뒤 완료 큐에 작업을 넣는다(할당
// 없음).
//
// AssetLoader의 내부 타입과 Impl 선언이다(AssetLoader*.cpp만 포함한다 — 정의는 기능별 파일에
// 나뉘어 있다: Resolve(초기화·해석·요청), Stages(정리·허가·완료 처리), Publish(공개·Pump·종료),
// AssetLoader.cpp(공개 API)).
namespace rocks {

constexpr uint32 LoaderNoIndex = AssetLoaderNoEntry;
// 패키지 경로 builder의 내장 용량이다("<루트>/Packages/xx/<36자>-<16자>.rpkg" — 루트가 짧으면 할당
// 없이 담긴다).
constexpr usize LoaderPathInlineBytes = 160;
// FindByPath 질의 키 builder의 내장 용량이다(경로 상한 256 byte 근처까지 할당 없이).
constexpr usize LoaderKeyInlineBytes = 272;

enum class LoaderCompletion : uint8 {
    None,
    Io,
    Worker
};

enum class LoaderRetire : uint8 {
    None,
    Fail,
    Abandon
};

// RootRef 칸의 상태다(11.7절 2): 빈 칸, 공개(entryLoaded가 가리킴), 퇴출(RetirePublished 뒤 —
// RootRef만 쥐고 ReleaseRetired를 기다림).
enum class LoaderSlot : uint8 {
    Free,
    Published,
    Retired
};

struct LoaderCompletionQueue;

// 패키지 하나의 로드 작업이다. 주소가 고정이어야 하므로(IO·worker가 포인터를 쥔다) 하나씩 할당한다.
struct LoaderPackageJob {
    explicit LoaderPackageJob(Allocator& allocator) noexcept
        : file(allocator), path(allocator), sidecarPath(allocator), optionalSidecarPath(allocator) {
    }

    LoaderCompletionQueue* queue = nullptr;
    // 매니페스트 머리(프로파일 대조 — 항목은 보지 않는다)와 이 작업의 항목이다(AS 22.4절 1 — 항목은
    // 주소가 고정이고 진행 중에는 바뀌지 않는다).
    const CookedManifest* manifest = nullptr;
    const CookedManifestEntry* entryData = nullptr;
    uint32 entry = 0;
    uint32 unit = 0;
    AssetLoaderPackagePhase phase = AssetLoaderPackagePhase::Queued;
    UniquePtr<PackageLoadState> state;
    Array<uint8> file;
    StringBuilder<LoaderPathInlineBytes> path;
    // sidecar 파일 경로다(AS 20.1 7 — 매니페스트 sidecarBytes가 0이면 비어 있다).
    StringBuilder<LoaderPathInlineBytes> sidecarPath;
    // 선택 sidecar 파일 경로다(AS 21.1 5 — 매니페스트 optionalSidecarBytes가 0이면 비어 있다).
    StringBuilder<LoaderPathInlineBytes> optionalSidecarPath;
    CookedPackageRead read;
    // io.Release가 남았는지다(Begin 성공 뒤 완료를 처리할 때까지).
    bool readBegun = false;
    // IO·worker에 넘긴 일이 있는지다(Game 스레드가 보는 값 — 완료를 꺼낼 때 지운다).
    bool asyncPending = false;
    // 버린 작업 표시다(worker가 원자 값으로 읽는다 — 1이면 Prepare를 하지 않는다).
    uint32 abandoned = 0;
    // 완료 결과(게시한 스레드가 쓰고, 큐 뮤텍스가 Game 스레드에 넘긴다).
    LoaderCompletion completion = LoaderCompletion::None;
    CookedPackageReadResult ioResult;
    ErrorCode workerError = ErrorCode::None;
    AssetDiagnostic workerDiagnostic;
    LoaderPackageJob* nextCompletion = nullptr;
    // 패키지의 임시 byte(파일 + bulkRawBytes, 포화)와 그중 tempBytesInFlight에 실제로 더한 양이다.
    uint64 tempBytes = 0;
    uint64 accountedBytes = 0;
    uint64 phaseStart = 0;
    uint64 phaseNanoseconds[AssetLoaderPackagePhaseCount] = {};
};

// 완료 큐다(침입 연결 — 게시에 할당이 없다).
struct LoaderCompletionQueue {
    platform::Mutex mutex;
    platform::ConditionVariable changed;
    LoaderPackageJob* head = nullptr;
    LoaderPackageJob* tail = nullptr;
};

inline void PostLoaderCompletion(LoaderPackageJob& job) noexcept {
    LoaderCompletionQueue& queue = *job.queue;
    queue.mutex.Lock();
    job.nextCompletion = nullptr;
    if (queue.tail == nullptr) {
        queue.head = &job;
    } else {
        queue.tail->nextCompletion = &job;
    }

    queue.tail = &job;
    // 깨움도 뮤텍스 안에서 한다 — 놓은 뒤에는 job·queue를 만지지 않는다(Game이 바로 지울 수 있다).
    queue.changed.NotifyAll();
    queue.mutex.Unlock();
}

inline void OnLoaderReadComplete(CookedPackageRead& read,
                                 const CookedPackageReadResult& result) noexcept {
    auto& job = *static_cast<LoaderPackageJob*>(read.owner);
    job.ioResult = result;
    job.completion = LoaderCompletion::Io;
    PostLoaderCompletion(job);
}

// worker 단계다(11.6절 3): 크기·SHA-256 → Prepare(압축 해제·검증) → 내용 대조.
inline void RunLoaderPrepare(void* context) noexcept {
    auto& job = *static_cast<LoaderPackageJob*>(context);
    job.completion = LoaderCompletion::Worker;
    job.workerError = ErrorCode::None;
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&job.abandoned) != 0) {
        job.workerError = ErrorCode::Cancelled;
        PostLoaderCompletion(job);
        return;
    }

    const CookedManifestEntry& entry = *job.entryData;
    AssetDiagnostic diagnostic;
    Result<void> step = CheckCookedPackageFile(entry, job.file.View(), &diagnostic);
    if (step) {
        step = job.state->Prepare(Move(job.file), &diagnostic);
    }

    if (step) {
        step = CheckCookedPackageContents(*job.manifest, entry, job.state->Contents(), &diagnostic);
    }

    if (!step) {
        job.workerError = step.Error();
        job.workerDiagnostic = diagnostic;
    }

    PostLoaderCompletion(job);
}

inline uint64 LoaderDefaultClock(void*) noexcept {
    return platform::MonotonicNanoseconds();
}

// 요청 기록이다(번호 재사용 — 세대로 옛 handle을 거른다).
struct LoaderRequest {
    uint32 generation = 1;
    bool used = false;
    uint32 nextFree = LoaderNoIndex;
    uint32 entry = 0;
    LoadPriority priority = LoadPriority::Normal;
    CancelToken cancel;
    AssetLoadState state = AssetLoadState::Pending;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    ObjectHandle package{};
    uint32 unit = LoaderNoIndex;
};

// 로드 단위(Hard SCC)다.
struct LoaderUnit {
    explicit LoaderUnit(Allocator& allocator) noexcept
        : members(allocator), jobs(allocator), dependencies(allocator), dependents(allocator),
          requests(allocator), publishedDeps(allocator), redirects(allocator) {
    }

    bool used = false;
    uint32 nextFree = LoaderNoIndex;
    AssetLoaderUnitPhase phase = AssetLoaderUnitPhase::Queued;
    // 구성 패키지(매니페스트 항목 번호 — 오름차순)와 허가 뒤의 작업(같은 순서)이다.
    Array<uint32> members;
    Array<LoaderPackageJob*> jobs;
    // 아직 공개되지 않은 의존 단위와 그 단위에 기대는 단위다.
    Array<uint32> dependencies;
    Array<uint32> dependents;
    // 이 단위의 패키지를 기다리는 Pending 요청이다.
    Array<uint32> requests;
    // 이 단위가 Hard로 기대는 공개된(PostLoad까지 마친) 패키지 항목이다(11.7절 2 — 공개 보유).
    // 해석 때 만난 것과 의존 단위가 끝나며 넘어온 것이고, 용량은 해석 때 미리 잡는다.
    Array<uint32> publishedDeps;
    // 구성 항목 의존(종류 무관) 중 해석 때 언어별 판으로 바뀐 (원본, 판) 쌍이다(원본 GuidLess 순 —
    // Localization 6.5절 LZ5d3b). 공개 때 import를 이 쌍으로 바꾼다(요청 뒤 언어가 바뀌어도 해석한
    // 의존과 같은 판을 잇는다).
    Array<LocalizedAssetRedirect> redirects;
    // publishedDeps의 보유를 publishedHolds에 걸었는지다(놓을 때 한 번만 놓는다).
    bool publishedHeld = false;
    uint32 unadmittedDependencies = 0;
    uint32 waitingDependencies = 0;
    uint32 interest = 0;
    uint32 preparedPackages = 0;
    uint32 aliveJobs = 0;
    // PostLoading 단위에서 다음에 PostLoad할 구성 번호다.
    uint32 postLoadNext = 0;
    LoadPriority priority = LoadPriority::Normal;
    uint64 sequence = 0;
    uint64 queuedAt = 0;
    uint64 tempBytes = 0;
    // 정리 작업 목록(침입 연결)이다.
    LoaderRetire retire = LoaderRetire::None;
    uint32 nextRetire = LoaderNoIndex;
    // 실패 원인(실패면): 처음 실패한 패키지 항목·오류·진단이다.
    uint32 failedEntry = LoaderNoIndex;
    ErrorCode failError = ErrorCode::None;
    AssetDiagnostic failDiagnostic;
};

// 바깥 코드를 부르는 동안 "콜백 중" 표시를 세우고 끝나면 이전 값으로 되돌린다(11.6절 18 — 호출마다
// 하나, 겹쳐도 바깥 표시를 먼저 풀지 않는다).
class LoaderCallbackScope {
public:
    explicit LoaderCallbackScope(bool& flag) noexcept : flag_(flag), previous_(flag) {
        flag_ = true;
    }

    ~LoaderCallbackScope() {
        flag_ = previous_;
    }

    LoaderCallbackScope(const LoaderCallbackScope&) = delete;
    LoaderCallbackScope& operator=(const LoaderCallbackScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

// 포화 덧셈이다(임시 byte 합 — bulkRawBytes는 u64 최댓값까지 유효하다, 11.6절 9).
inline uint64 LoaderSaturatingAdd(uint64 left, uint64 right) noexcept {
    return right > NumericLimits<uint64>::Max() - left ? NumericLimits<uint64>::Max()
                                                       : left + right;
}

// 여러 할당 단계의 처음 실패를 first에 남긴다(단계는 모두 실행한다 — 실패 뒤 단계는 버릴 상태에
// 용량만 더 잡는다).
inline void LoaderKeepFirst(ErrorCode& first, Result<void>&& result) noexcept {
    if (first == ErrorCode::None && !result) {
        first = result.Error();
    }
}

inline bool LoaderValidPriority(LoadPriority priority) noexcept {
    return static_cast<uint32>(priority) < LoadPriorityCount;
}

// PrepareAddEntries가 잡은 준비 묶음이다(AS 22.4절 1 — CommitAddEntries는 할당 없이 이것을
// 표에 옮긴다).
struct LoaderEntryBatch {
    explicit LoaderEntryBatch(Allocator& allocator) noexcept
        : entries(allocator), slots(allocator), removeSlots(allocator), keyBytes(allocator),
          keyBegin(allocator), keyEnd(allocator), keyOrder(allocator) {
    }

    void Clear() noexcept {
        pending = false;
        tableSize = 0;
        entries.Clear();
        slots.Clear();
        removeSlots.Clear();
        keyBytes.Clear();
        keyBegin.Clear();
        keyEnd.Clear();
        keyOrder.Clear();
    }

    bool pending = false;
    // 확정 뒤의 칸 수다.
    uint32 tableSize = 0;
    // 덮거나 더할 항목(같은 항목은 빠졌다)과 그 칸 번호다.
    Array<UniquePtr<CookedManifestEntry>> entries;
    Array<uint32> slots;
    // 빈 칸으로 만들 칸(오름차순)이다.
    Array<uint32> removeSlots;
    // entries[i]의 경로 caseless 키와 entries 번호의 키 순서다.
    Array<char> keyBytes;
    Array<uint64> keyBegin;
    Array<uint64> keyEnd;
    Array<uint32> keyOrder;
};

struct AssetLoader::Impl {
    Impl(AssetLoader& owner, const AssetLoaderConfig& config) noexcept
        : owner(owner), config(config), allocator(*config.allocator),
          access(config.registry->OwnerAccess()), root(allocator), entryData(allocator),
          entryOwned(allocator), entryById(allocator), entryUnit(allocator), entryLoaded(allocator),
          entryJobs(allocator), keyBytes(allocator), keyBegin(allocator), keyEnd(allocator),
          keyOrder(allocator), keyOrderNext(allocator), entryMark(allocator), batch(allocator),
          loadedRoots(allocator), loadedHandles(allocator), slotStates(allocator),
          slotRedirects(allocator), freeLoadedSlots(allocator), publishedHolds(allocator),
          published(allocator), requests(allocator), units(allocator), admitCandidates(allocator),
          readyUnits(allocator), postLoadUnits(allocator), componentIndex(allocator),
          componentEntries(allocator), componentFirst(allocator), componentTargets(allocator),
          sccMembers(allocator), sccStarts(allocator), newUnits(allocator),
          dependencyCounts(allocator), workStack(allocator) {
    }

    AssetLoader& owner;
    const AssetLoaderConfig& config;
    Allocator& allocator;
    ObjectAccessContext access;
    uint64 ownerThread = 0;
    StringBuilder<LoaderPathInlineBytes> root;
    bool shutDown = false;
    // 바깥 코드(PostLoad handler·관찰자·시험 hook·IO·worker·시계·프레임 판정·공개 트랜잭션)가
    // 불리는 중인지다(11.6절 18 — 상태를 바꾸는 공개 함수는 WrongContext). LoaderCallbackScope로만
    // 바꾼다. (시계는 const 조회 안에서도 불리므로 mutable이다.)
    mutable bool inCallback = false;
    // 언어별 에셋 판 해석 표다(빌림 — SetLocalizedRedirects, null이면 바꾸지 않는다).
    const LocalizedAssetRedirects* redirects = nullptr;

    // 항목 표다(AS 22.4절 1): 칸 → 항목(Initialize 때는 빌린 매니페스트의 항목, 덧붙이거나 바꾼
    // 항목은 entryOwned가 소유 — 주소가 고정이다. 빈 칸은 null)과 id → 칸 색인(빈 칸의 id도
    // 남는다 — 같은 id를 다시 더하면 그 칸을 쓴다)이다.
    Array<const CookedManifestEntry*> entryData;
    Array<UniquePtr<CookedManifestEntry>> entryOwned;
    HashMap<AssetId, uint32, SeededHash<AssetId>> entryById;
    // 칸마다 진행 중 단위 번호와 공개 번호(없으면 LoaderNoIndex)다.
    Array<uint32> entryUnit;
    Array<uint32> entryLoaded;
    // 칸마다 살아 있는 작업 수다(버린 단위의 작업도 IO·worker가 끝낼 때까지 센다 — 그동안 worker가
    // 항목 포인터를 읽으므로 바꿀 수 없다).
    Array<uint32> entryJobs;
    // FindByPath 색인: caseless 키 byte(덧붙이기만 — 바꾼 칸의 옛 키는 남는다), 칸마다 키 범위,
    // 키 순으로 정렬한 산 칸 번호와 그 병합 작업 공간이다.
    Array<char> keyBytes;
    Array<uint64> keyBegin;
    Array<uint64> keyEnd;
    Array<uint32> keyOrder;
    Array<uint32> keyOrderNext;
    // 확정이 옛 키 순서에서 바뀌는 칸·빼는 칸을 거르는 칸별 표시다(확정 밖에서는 모두 0).
    Array<uint8> entryMark;
    LoaderEntryBatch batch;
    // remove가 있는 준비가 남는 항목 표 전체를 훑은 횟수다(불변식 검사 — Describe).
    uint64 entryInvariantScans = 0;
    // 공개한 패키지다. 칸 상태(LoaderSlot)는 빈 칸·공개·퇴출이고, ReleaseRetired가 돌려준 칸은
    // freeLoadedSlots로 다시 쓴다.
    Array<RootRef<Object>> loadedRoots;
    Array<ObjectHandle> loadedHandles;
    Array<uint8> slotStates;
    // 칸의 패키지가 로드 때 언어별 판으로 이은 Hard 의존 (원본, 판) 쌍이다(원본 GuidLess 순 — 대개
    // 비었다). 단위 쌍(LoaderUnit::redirects)은 공개 때 버리므로 칸을 비울 때까지 여기 남긴다
    // (AppendLoadedHardDependencies).
    Array<Array<LocalizedAssetRedirect>> slotRedirects;
    Array<uint32> freeLoadedSlots;
    // 항목마다 그 공개 패키지에 기대는 진행 중 단위 수다(11.7절 2 — 공개 보유).
    Array<uint32> publishedHolds;
    // TakePublished가 꺼내 갈 기록(PostLoad까지 끝난 패키지)과 다음 순번이다. pendingPublished는
    // 공개됐지만 아직 PostLoad 중인 패키지 수다(그 기록 용량을 공개 때 미리 잡는다).
    Array<AssetLoaderPublished> published;
    usize pendingPublished = 0;
    uint64 nextPublishedGroup = 0;

    Array<LoaderRequest> requests;
    uint32 freeRequest = LoaderNoIndex;
    Array<LoaderUnit> units;
    uint32 freeUnit = LoaderNoIndex;
    uint32 usedUnits = 0;
    // 허가 후보(의존 단위가 모두 허가됨)와 공개 준비 단위다. 용량은 단위 표 크기 이상으로 미리
    // 잡는다(추가에 할당이 없다).
    Array<uint32> admitCandidates;
    Array<uint32> readyUnits;
    // PostLoad를 기다리는 공개된 단위다(용량은 위 둘과 같이 잡는다).
    Array<uint32> postLoadUnits;
    uint32 retireHead = LoaderNoIndex;
    uint32 retireTail = LoaderNoIndex;

    // ResolveManifest 작업 공간이다(항목 표 크기 — 쓴 칸은 끝에 되돌린다).
    // componentIndex는 항목마다 이번 해석 그래프의 지역 번호(없으면 LoaderNoIndex),
    // componentEntries는 지역 번호 → 항목, componentFirst·componentTargets는 지역 그래프 CSR(Core
    // 공용 SCC가 읽는다)이다.
    Array<uint32> componentIndex;
    Array<uint32> componentEntries;
    Array<uint32> componentFirst;
    Array<uint32> componentTargets;
    Array<uint32> sccMembers;
    Array<uint32> sccStarts;
    Array<uint32> newUnits;
    Array<uint32> dependencyCounts;
    Array<uint32> workStack;

    // Resolve가 만난 빈 Hard 대상과 그 참조자다(NotFound 진단 — AS 22.4절 1 방어).
    AssetId resolveMissing{};
    AssetId resolveReferrer{};

    LoaderCompletionQueue queue;
    // IO·worker에 넘긴 일 수다(Game 스레드 값).
    uint32 asyncInFlight = 0;
    uint32 packagesInFlight = 0;
    uint64 tempBytesInFlight = 0;
    uint64 admissions = 0;
    uint64 nextSequence = 0;
    uint64 syncWaits = 0;
    uint64 syncWaitNanoseconds = 0;
    // 최근 동기 대기 고리(다음 쓸 자리 = syncWaits % 용량)다.
    AssetLoaderSyncWait recentWaits[AssetLoaderSnapshot::RecentSyncWaitCapacity] = {};

    // 바깥 코드(설정 시계)는 콜백 중 표시 안에서 부른다(11.6절 18).
    uint64 Now() const noexcept;

    bool OnOwnerThread() const noexcept;

    // asset의 산 칸 번호다(없거나 빈 칸이면 LoaderNoIndex).
    uint32 FindEntry(AssetId asset) const noexcept;

    // asset의 칸 번호다(빈 칸 포함 — 없으면 LoaderNoIndex).
    uint32 FindSlot(AssetId asset) const noexcept;

    // 산 칸을 바꾸거나 뺄 수 있는지다(공개·진행 중 단위·남은 작업이 없음 — 퇴출 칸은 된다).
    bool CanReplaceSlot(uint32 slot) const noexcept;

    // 산 칸의 바꾸기 상태다(AS 22.4절 1 — Held: 공개·진행 중 단위, Draining: 버린 작업만 남음).
    AssetEntryReplaceState ReplaceState(uint32 slot) const noexcept;

    // 준비 묶음이 있는 동안 상태를 바꾸는 로더 호출은 계약 위반이다(platform::Fatal).
    void RequireNoEntryBatch() const noexcept;

    // ---- 항목 추가(AS 22.4절 1, AssetLoaderEntries.cpp) ----

    Result<uint32> PrepareEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                                  AssetDiagnostic* failure) noexcept;

    void CommitEntries() noexcept;

    const CookedManifestEntry& Entry(uint32 entry) const noexcept {
        return *entryData[entry];
    }

    AssetId EntryAsset(uint32 entry) const noexcept;

    LoadPriority Effective(const LoaderUnit& unit) const noexcept;

    // a가 b보다 먼저인지다(실효 우선순위 → 생성 순서).
    bool Before(uint32 a, uint32 b) const noexcept;

    // ---- 초기화 ----

    Result<void> BuildPathIndex() noexcept;

    StringView KeyOf(uint32 entry) const noexcept;

    Result<void> Initialize(AssetDiagnostic* failure) noexcept;

    // ---- 단위 표 ----

    // 단위 칸 하나를 꺼낸다(용량은 호출자가 미리 잡았다 — 할당하지 않는다).
    uint32 TakeUnitSlot() noexcept;

    // 단위가 건 공개 보유를 놓는다(공개·실패·버림·칸 반납 — 한 번만, 11.7절 2).
    void ReleasePublishedHolds(LoaderUnit& unit) noexcept;

    void FreeUnitSlot(uint32 index) noexcept;

    static void RemoveValue(Array<uint32>& values, uint32 value) noexcept;

    // ---- ResolveManifest(11.6절 2) ----

    void ResetComponents() noexcept;

    // 항목 entry의 i번째 의존이 이번 해석에서 따라갈 Hard 대상이면 그 항목 번호, 아니면
    // LoaderNoIndex다.
    uint32 HardTarget(uint32 entry, uint32 position) const noexcept;
    // 해석 표로 바꾼 의존 대상이다(표가 없으면 그대로).
    AssetId RedirectDependency(AssetId asset) const noexcept;
    // 단위 구성 항목의 의존 중 바뀌는 것을 단위 쌍 목록에 넣는다(정렬·중복 없음).
    Result<void> PinRedirects(LoaderUnit& unit) noexcept;
    // 구성 패키지마다(members 순서) 그 Hard 의존 중 판으로 바뀐 쌍을 out에 모은다(공개 뒤 칸이
    // 쥔다 — slotRedirects). 오류: 할당 실패.
    Result<void> KeepMemberRedirects(const LoaderUnit& unit,
                                     Array<Array<LocalizedAssetRedirect>>& out) const noexcept;

    bool IsNew(uint32 entry) const noexcept;

    // root에서 닿는 새 항목들의 SCC를 sccMembers·sccStarts에 의존 먼저 순서로 담는다(새 항목을 모아
    // 지역 CSR 그래프를 만들고 Core algo::ForEachStrongComponent를 root부터 돌린다).
    Result<void> FindComponents(uint32 rootEntry) noexcept;

    // 새 단위들을 지운다(해석 실패 되돌림 — 아직 다른 단위·항목 표에 잇지 않았다).
    void DiscardNewUnits() noexcept;

    // rootEntry에서 새 단위들을 만들어 잇는다. 성공하면 rootEntry가 속한 단위 번호를 준다(그 단위의
    // 요청 자리 하나와 Boost 작업 목록 용량도 잡는다). 실패(할당)면 로더 상태는 그대로다.
    Result<uint32> Resolve(uint32 rootEntry) noexcept;

    // unit과 그 의존 단위의 우선순위를 priority로 올린다(UE UpdatePackagePriorityRecursive —
    // 올리기만 한다). workStack 용량은 단위 표 크기 이상이다.
    void Boost(uint32 start, LoadPriority priority) noexcept;

    // ---- 요청 ----

    bool ValidHandle(AssetLoadHandle handle) const noexcept;

    void FinishRequest(uint32 index, AssetLoadState state, ErrorCode error,
                       const AssetDiagnostic& diagnostic, ObjectHandle package) noexcept;

    void FreeRequest(uint32 index) noexcept;

    // ---- 정리(실패·버림 — 침입 목록, 할당 없음) ----

    void QueueRetire(uint32 unit, LoaderRetire kind) noexcept;

    void DropInterest(uint32 unit) noexcept;

    // 실패한 단위 unit의 원인을 적고 정리 목록에 넣는다.
    void FailUnit(uint32 unit, uint32 failedEntry, ErrorCode error,
                  const AssetDiagnostic& diagnostic) noexcept;

    // job을 지운다. IO 요청은 완료를 처리할 때(HandleCompletion) 이미 돌려줬다 — 진행 중 일이 남은
    // 작업은 지우지 않는다.
    void DestroyJob(LoaderPackageJob* job) noexcept;

    void RemoveFromLists(uint32 unit) noexcept;

    void ProcessRetire() noexcept;

    // ---- 허가(11.6절 9) ----

    uint64 UnitBytes(const LoaderUnit& unit) const noexcept;

    void SetPhase(LoaderPackageJob& job, AssetLoaderPackagePhase phase) noexcept;

    Result<void> BeginPackage(uint32 unit, uint32 member, AssetDiagnostic& diagnostic) noexcept;

    void AdmitUnit(uint32 unit) noexcept;

    uint32 Admit() noexcept;

    // ---- 완료 처리 ----

    void MarkReadyIfDone(uint32 unit) noexcept;

    // 작업 job을 단위 목록에서 빼고 지운다(버린 단위의 진행 중 작업이 끝났을 때).
    void DrainRetiredJob(LoaderPackageJob* job) noexcept;

    void HandleCompletion(LoaderPackageJob* job) noexcept;

    uint32 DrainCompletions() noexcept;

    void CheckCancellations() noexcept;

    // Pending 요청을 끝내고 관심을 놓는다(정리는 호출자가 ProcessRetire로).
    void CancelRequest(uint32 index, ErrorCode error) noexcept;

    // ---- 공개(11.6절 10) ----

    uint32 PickReady() const noexcept;

    // 실패 진단의 asset이 구성 패키지면 그 항목, 아니면 첫 구성 항목이다.
    uint32 FailedMember(const LoaderUnit& unit, AssetId asset) const noexcept;

    void InstantiateUnit(uint32 unit) noexcept;

    // PostLoad를 마친 단위를 끝낸다: 요청 Succeeded, 기대는 단위의 의존 목록에서 빠지고 칸을
    // 돌려준다.
    void FinishUnit(uint32 unit) noexcept;

    // PostLoad 차례인 단위(의존 단위의 PostLoad가 모두 끝남) 중 가장 먼저인 것이다(없으면 NoIndex).
    uint32 PickPostLoad() const noexcept;

    // 단위 unit의 다음 구성 패키지 하나를 PostLoad한다. handler가 도는 동안은 콜백 중 표시를
    // 쥐고(상태를
    // 바꾸는 재진입 거부), 단위 참조를 쥐지 않는다(돌아온 뒤 다시 찾는다).
    void PostLoadNext(uint32 unit) noexcept;

    // ---- Pump ----

    AssetLoaderPumpResult PumpOnce(const AssetLoaderPumpBudget& budget) noexcept;

    // ---- 종료 ----

    void ShutdownAll() noexcept;

    void WaitCompletions() noexcept;
};

} // namespace rocks
