#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/CancelToken.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <AssetRuntime/LocalizedAssetRedirects.h>
#include <AssetRuntime/PackageLoad.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>

// 쿠킹 패키지 로더다(Docs/Design/AssetSystem 11.2–11.6절, A1c). 쿠킹 매니페스트에서 요청
// 에셋의 Hard 전이 폐포를 구하고(ResolveManifest) Hard SCC마다 로드 단위를 만들어, 패키지를
// IO(CookedPackageIo) → worker(크기·SHA-256 → Prepare(압축 해제·검증) → 내용 대조) → Game Pump(단위
// 하나를 한 트랜잭션으로 InstantiatePackages → Commit)로 진행한다. UE 5.8
// AsyncLoading2(FAsyncLoadingThread2· EAsyncPackageLoadingState2) 대응이다.
//
// 요청 관심·lease·scope·OnReady callback·상주 단위 해제는 그 위의 AssetManager(A1d) 몫이다. 이
// 로더는 공개한 패키지를 Shutdown까지 붙잡는다.
//
// 사용 예(엔진 프레임):
//   AssetLoader loader(config);
//   if (auto started = loader.Initialize(&failure); !started) { ... }
//   auto handle = loader.Request({heroId, LoadPriority::High, cancel});
//   // 프레임마다:
//   loader.Pump({4, 2'000'000});   // 단위 4개 또는 2 ms
//   auto status = loader.Status(handle.Value());
//   if (status.Value().state == AssetLoadState::Succeeded) { use(status.Value().package); }
//   loader.Release(handle.Value());
//
// 스레드: 모든 공개 함수는 Initialize를 부른 스레드(에셋 객체 Registry의 소유 스레드 — Game)
// 전용이다. 다른 스레드에서 부르면 WrongThread다. IO 완료와 worker 단계는 다른 스레드에서 돌고
// 결과는 완료 큐로 Pump에 넘어온다.
//
// 재진입(11.6절 18): 로더가 Game 스레드에서 부르는 바깥 코드 — PostLoad handler·관찰자·시험 hook·
// IO Begin·Release·worker Run·시계·프레임 판정·공개 트랜잭션(InstantiatePackages·Commit·롤백 안의
// 클래스 생성자·소멸자, 필드 codec·Validate hook·Required 검사) — 안에서 상태를 바꾸는 공개 함수는
// WrongContext이고 읽기는 된다. 로더 allocator는 그 밖이다(스레드를 가리지 않는 메모리 서비스 —
// 호출자에게 재진입하지 않는다).
namespace rocks {

class WorkerScheduler;

// 항목 표에 없는 칸 번호다(AssetLoader::FindEntryIndex).
inline constexpr uint32 AssetLoaderNoEntry = NumericLimits<uint32>::Max();

// 로드 우선순위다(11.6절 8, UE TAsyncLoadPriority 대응). 높을수록 먼저 허가·공개한다. 단위의
// 우선순위는 올라가기만 하고 의존 단위로 전파된다.
enum class LoadPriority : uint8 {
    Low,
    Normal,
    High,
    Critical
};

inline constexpr uint32 LoadPriorityCount = static_cast<uint32>(LoadPriority::Critical) + 1;

// worker 단계를 실행하는 경계다(11.6절 5). 기본 구현은 WorkerSchedulerLoaderWorker이고 시험은
// 손으로 돌리는 구현을 끼운다.
class AssetLoaderWorker {
public:
    using Job = void (*)(void* context) noexcept;

    // job(context)를 어느 스레드에서 정확히 한 번 실행한다. 실패(할당·종료)면 실행하지 않고 그
    // 오류를 돌려준다. 작업 자리가 잠깐 모자란 것은 실패가 아니다: 받아서 자리가 날 때 실행한다.
    // 부르는 쪽은 언제 다시 불러야 하는지 알 수 없기 때문이다. 아무 스레드에서 동시에 불릴 수
    // 있다(로더는 Game 스레드에서, 스트리밍 bulk는 worker·IO 완료 스레드에서도 부른다 — AS 20.6 8).
    // 로더가 부르는 동안 로더 상태를 바꾸는 호출은 WrongContext다(11.6절 18).
    virtual Result<void> Run(Job job, void* context) noexcept = 0;

protected:
    ~AssetLoaderWorker() = default;
};

// WorkerScheduler에 제출하는 worker 구현이다(작업 묶음 하나를 allocator로 만든다). scheduler가
// 가득 차 있어도 받게 한다(WorkerSubmitOptions::queueBeyondLimit). scheduler와
// allocator는 이 객체와 로더보다 오래 살아야 한다.
class ROCKS_ASSETRUNTIME_API WorkerSchedulerLoaderWorker final : public AssetLoaderWorker {
public:
    WorkerSchedulerLoaderWorker(WorkerScheduler& scheduler, Allocator& allocator) noexcept
        : scheduler_(scheduler), allocator_(allocator) {
    }

    Result<void> Run(Job job, void* context) noexcept override;

private:
    WorkerScheduler& scheduler_;
    Allocator& allocator_;
};

// 동기 대기 하나의 기록이다(11.6절 11).
struct AssetLoaderSyncWait {
    // 호출 지점(호출자가 준 정적 문자열 — 예: "TextureTool::Main")이다.
    const char* site = nullptr;
    AssetId asset{};
    uint64 nanoseconds = 0;
};

// 로더 관찰자다(Rocks Lens 연결은 EngineAssets가 이것으로 한다). Game 스레드에서 불리며 그동안 로더
// 상태를 바꾸는 함수는 WrongContext다(11.6절 18 — PostLoad handler와 같다).
class AssetLoaderObserver {
public:
    virtual void OnSyncWait(const AssetLoaderSyncWait& wait) noexcept = 0;

protected:
    ~AssetLoaderObserver() = default;
};

// PostLoad 단계 handler다(11.6절 16, UE UObject::PostLoad 호출 단계 대응). 공개한 단위의 패키지마다
// Game 스레드에서 한 번 불린다(의존 단위의 PostLoad가 끝난 뒤, 단위 안은 AssetId 순). 실패하지
// 않는다. 도는 동안 로더 상태를 바꾸는 함수(Request·SetPriority·Release·Pump·WaitForCompletions·
// WaitFor·Shutdown)는 WrongContext이고 읽기(Status·Describe·FindByPath·AssetType·FindPackage)는
// 된다(11.6절 18). 클래스별 dispatch는 handler를 준 쪽(EngineAssets — A5에서 클래스 hook과 연결)이
// 정한다.
class AssetPostLoadHandler {
public:
    virtual void PostLoad(ObjectHandle package, AssetId asset) noexcept = 0;

protected:
    ~AssetPostLoadHandler() = default;
};

// 동시 진행·임시 메모리 상한이다(11.6절 9).
struct AssetLoaderLimits {
    static constexpr uint32 DefaultMaxPackagesInFlight = 32;
    static constexpr uint64 DefaultMaxTempBytes = uint64{512} * 1024 * 1024;
    static constexpr uint32 DefaultAgingAdmissions = 16;

    // 허가된(IO·worker·공개 대기) 패키지 수의 상한이다(1 이상).
    uint32 maxPackagesInFlight = DefaultMaxPackagesInFlight;
    // 허가된 패키지의 임시 byte(파일 크기 + bulkRawBytes) 합의 상한이다.
    uint64 maxTempBytes = DefaultMaxTempBytes;
    // 대기 중 다른 단위가 이만큼 허가될 때마다 실효 우선순위가 한 단계 오른다(1 이상).
    uint32 agingAdmissions = DefaultAgingAdmissions;
};

// 로더 설정이다. 포인터는 모두 로더보다 오래 살아야 한다.
struct AssetLoaderConfig {
    // 로더 상태·패키지 로드 상태·압축을 푼 bulk의 allocator다. 여러 스레드의 할당·해제를 지원해야
    // 하고 로더가 공개한 Package(Registry)보다 오래 살아야 한다(AS 5.7절 16).
    Allocator* allocator = nullptr;
    // 에셋 객체 Registry(패키지 정책)와 그 TypeRegistry다.
    ObjectRegistry* registry = nullptr;
    TypeRegistry* types = nullptr;
    // 읽은(서명 확인을 마친) 쿠킹 매니페스트다.
    const CookedManifest* manifest = nullptr;
    // 쿠킹 루트다(패키지 경로 = 루트 + "/" + AppendCookedPackagePath). Initialize가 복사한다.
    StringView cookedRoot;
    // 실행 프로파일 id다(매니페스트와 다르면 Initialize가 IncompatibleCook).
    StringView runtimeProfile;
    CookedPackageIo* io = nullptr;
    AssetLoaderWorker* worker = nullptr;
    AssetLoaderObserver* observer = nullptr;
    AssetLoaderLimits limits;
    // 패키지 로드 옵션의 기준이다(읽기 옵션·그래프 한도). expectedKind는 Cooked로,
    // maxBulkRawBytes는 패키지마다 매니페스트 bulkRawBytes로 바꿔 쓴다(AS 5.7절 11).
    PackageLoadOptions packageOptions;
    // 시계다(ns, 단조). null이면 platform::MonotonicNanoseconds다. 시계와 inFrame도 콜백이다 — 그
    // 안에서 로더 상태를 바꾸는 호출은 WrongContext다(11.6절 18).
    uint64 (*clock)(void* context) noexcept = nullptr;
    void* clockContext = nullptr;
    // "프레임 실행 중" 판정이다(참이면 WaitFor가 WrongContext). null이면 언제나 거짓이다.
    bool (*inFrame)(void* context) noexcept = nullptr;
    void* inFrameContext = nullptr;
    // PostLoad 단계 handler다(null이면 공개와 함께 PostLoad가 끝난 것으로 본다).
    AssetPostLoadHandler* postLoad = nullptr;
    // 시험 hook: 완료 대기가 조건 변수에서 실제로 기다리기 직전에 불린다(완료 큐 뮤텍스를 쥔 채).
    // 상태를 바꾸는 호출은 WrongContext이고 읽기는 된다(11.6절 17·18).
    void (*waitEntered)(void* context) noexcept = nullptr;
    void* waitEnteredContext = nullptr;
};

// 요청이다(AS 11.1절 AssetRequest의 로더 쪽 부분 — expectedType·ReadyMask·scope는 AssetManager).
struct AssetLoadRequest {
    AssetId id{};
    LoadPriority priority = LoadPriority::Normal;
    CancelToken cancel;
};

// 요청 기록의 handle이다(번호·세대 — 돌려준 뒤에는 StaleHandle).
struct AssetLoadHandle {
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    uint32 index = NoIndex;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return index != NoIndex;
    }
};

enum class AssetLoadState : uint8 {
    Pending,
    Succeeded,
    Failed,
    Cancelled
};

// 요청 하나의 결과다.
struct AssetLoadStatus {
    AssetLoadState state = AssetLoadState::Pending;
    // Succeeded·Pending이면 None이다.
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    // Succeeded면 공개된 Package handle이다.
    ObjectHandle package{};
};

// Pump 예산이다(11.6절 10). 단위 사이에서 검사하고, 준비된 단위가 있으면 적어도 하나를 공개한다.
struct AssetLoaderPumpBudget {
    static constexpr uint32 UnlimitedUnits = NumericLimits<uint32>::Max();
    static constexpr uint64 UnlimitedNanoseconds = NumericLimits<uint64>::Max();

    uint32 maxUnits = UnlimitedUnits;
    uint64 maxNanoseconds = UnlimitedNanoseconds;
    // PostLoad 호출 수 상한이다(시간 예산은 공개와 같이 쓴다, 11.6절 16).
    uint32 maxPostLoads = UnlimitedUnits;
};

struct AssetLoaderPumpResult {
    // 이번 Pump가 처리한 IO·worker 완료 수다.
    uint32 completions = 0;
    // 허가한 단위 수다.
    uint32 admittedUnits = 0;
    // 공개를 시도한 단위 수다(실패 포함).
    uint32 instantiatedUnits = 0;
    // 부른 PostLoad 수다.
    uint32 postLoads = 0;
    // 예산 때문에 남긴 공개 준비 단위가 있는지다.
    bool budgetExhausted = false;
};

// 상태 관측(11.6절 12)의 표다.
enum class AssetLoaderUnitPhase : uint8 {
    // 허가 대기다.
    Queued,
    // 허가됐고 패키지가 IO·worker에 있거나 의존 단위를 기다린다.
    Loading,
    // 패키지가 모두 Prepared이고 의존 단위도 공개돼 Pump를 기다린다.
    Ready,
    // 관심이 0이 돼 버렸고 진행 중 IO·worker가 끝나기를 기다린다.
    Abandoned,
    // 실패했고 진행 중 IO·worker가 끝나기를 기다린다.
    Failed,
    // 공개했고 PostLoad를 기다리거나 하는 중이다(요청은 PostLoad가 끝나야 Succeeded).
    PostLoading
};

enum class AssetLoaderPackagePhase : uint8 {
    Queued,
    Reading,
    Preparing,
    Prepared,
    Count
};

inline constexpr uint32 AssetLoaderPackagePhaseCount =
    static_cast<uint32>(AssetLoaderPackagePhase::Count);

// 단위가 지금 기다리는 것이다.
enum class AssetLoaderWait : uint8 {
    None,
    // 동시 진행·임시 메모리 상한(또는 앞선 후보)에 걸려 허가를 기다린다.
    Admission,
    // 의존 단위(waitingOn)의 허가를 기다린다.
    DependencyAdmission,
    // 의존 단위(waitingOn)의 공개를 기다린다.
    Dependency,
    Io,
    Worker,
    // 공개 준비가 끝나 Pump 예산을 기다린다.
    Pump,
    // 의존 단위(waitingOn)의 PostLoad를 기다린다.
    PostLoadDependency,
    // 자기 PostLoad 차례(Pump 예산)를 기다린다.
    PostLoad
};

struct AssetLoaderRequestInfo {
    AssetLoadHandle handle;
    AssetId asset{};
    LoadPriority priority = LoadPriority::Normal;
    AssetLoadState state = AssetLoadState::Pending;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    // Pending이면 단위 번호, 아니면 NoIndex다.
    uint32 unit = AssetLoadHandle::NoIndex;
};

struct AssetLoaderUnitInfo {
    uint32 unit = 0;
    // 구성 패키지 중 AssetId가 가장 작은 것이다(단위를 가리키는 이름).
    AssetId asset{};
    AssetLoaderUnitPhase phase = AssetLoaderUnitPhase::Queued;
    LoadPriority priority = LoadPriority::Normal;
    LoadPriority effectivePriority = LoadPriority::Normal;
    uint32 packages = 0;
    uint32 preparedPackages = 0;
    uint32 interest = 0;
    AssetLoaderWait waiting = AssetLoaderWait::None;
    // waiting이 의존이면 그 단위의 첫 패키지 에셋이다.
    AssetId waitingOn{};
    uint64 tempBytes = 0;
    // phase가 Failed면 처음 실패한 패키지·오류·진단이다(11.6절 12).
    AssetId failedAsset{};
    ErrorCode failError = ErrorCode::None;
    AssetDiagnostic failDiagnostic;
};

struct AssetLoaderPackageInfo {
    AssetId asset{};
    uint32 unit = 0;
    AssetLoaderPackagePhase phase = AssetLoaderPackagePhase::Queued;
    uint64 tempBytes = 0;
    // 단계별 누적 시간이다(지금 단계는 조회 시각까지 포함).
    uint64 phaseNanoseconds[AssetLoaderPackagePhaseCount] = {};
};

struct AssetLoaderSnapshot {
    // 남기는 최근 동기 대기 수다(11.5절 3의 강제 대기 위치).
    static constexpr uint32 RecentSyncWaitCapacity = 8;

    explicit AssetLoaderSnapshot(Allocator& allocator) noexcept
        : requests(allocator), units(allocator), packages(allocator) {
    }

    Array<AssetLoaderRequestInfo> requests;
    Array<AssetLoaderUnitInfo> units;
    Array<AssetLoaderPackageInfo> packages;
    uint32 loadedPackages = 0;
    uint32 packagesInFlight = 0;
    uint64 tempBytesInFlight = 0;
    uint64 syncWaits = 0;
    uint64 syncWaitNanoseconds = 0;
    // remove가 있는 항목 준비(PrepareAddEntries)가 남는 항목 표 전체를 훑은 횟수다(Hard·bundle
    // 대상 불변식 검사 — AS 22.4절 1. remove가 없으면 훑지 않는다).
    uint64 entryInvariantScans = 0;
    // 최근 동기 대기(오래된 것부터 recentSyncWaitCount개)다.
    AssetLoaderSyncWait recentSyncWaits[RecentSyncWaitCapacity] = {};
    uint32 recentSyncWaitCount = 0;
};

// 이름이다(로그·도구용, 정적 수명). 모르는 값은 "Unknown"이다.
ROCKS_ASSETRUNTIME_API const char* LoadPriorityName(LoadPriority priority) noexcept;
ROCKS_ASSETRUNTIME_API const char* AssetLoadStateName(AssetLoadState state) noexcept;
ROCKS_ASSETRUNTIME_API const char* AssetLoaderUnitPhaseName(AssetLoaderUnitPhase phase) noexcept;
ROCKS_ASSETRUNTIME_API const char*
AssetLoaderPackagePhaseName(AssetLoaderPackagePhase phase) noexcept;
ROCKS_ASSETRUNTIME_API const char* AssetLoaderWaitName(AssetLoaderWait wait) noexcept;

// PostLoad까지 끝난 공개 패키지 하나다(TakePublished — 11.7절 2). group은 같은 단위(SCC)로 함께
// 끝난 패키지가 같은 값을 갖는 순번(로더 수명 동안 증가)이고, slot은 로더가 쥔 RootRef 칸 번호다
// (ReleaseRetired에 넘긴다).
struct AssetLoaderPublished {
    AssetId asset;
    ObjectHandle package{};
    uint64 group = 0;
    uint32 slot = 0;
};

// 로더 항목 칸을 바꿀 수 있는지다(AS 22.4절 1 — 에디터 원천의 넘기기 판정).
//   Free: 표에 없거나 빈 칸이거나 바꿀 수 있다.
//   Held: 공개(퇴출 전)이거나 진행 중 단위에 있다(바뀌지 않는다).
//   Draining: 버린 단위의 작업만 IO·worker에 남았다(로더 Pump가 거두면 Free).
enum class AssetEntryReplaceState : uint8 {
    Free,
    Held,
    Draining
};

class ROCKS_ASSETRUNTIME_API AssetLoader final : public PackageImportResolver {
public:
    explicit AssetLoader(const AssetLoaderConfig& config) noexcept;
    // Shutdown하지 않았으면 Shutdown한다. 초기화된 로더를 소유 스레드가 아닌 곳에서 파괴하면
    // platform::Fatal이다(진행 중 IO·worker를 남긴 채 상태를 지우는 수명 오류).
    ~AssetLoader();
    AssetLoader(const AssetLoader&) = delete;
    AssetLoader& operator=(const AssetLoader&) = delete;

    // 설정을 확인하고 경로 색인·항목 표를 만든다. 이 함수를 부른 스레드가 소유 스레드가 된다.
    //
    // 오류: null 포인터·0 한도·패키지 정책이 아닌 Registry·Registry와 다른 TypeRegistry는
    // InvalidArgument, 두 번째 호출은 InvalidArgument, 매니페스트 규칙 위반은
    // ValidateCookedManifest의 진단(CorruptPackage / InvalidArgument), 매니페스트 profileId ≠
    // runtimeProfile은
    // IncompatibleCook / Unsupported(section = ProfileId), 할당 실패는 그 오류(진단 None)다.
    Result<void> Initialize(AssetDiagnostic* failure = nullptr) noexcept;

    // 요청을 낸다. 이미 공개한 패키지면 바로 Succeeded이고, 진행 중 단위에 닿으면 합류한다.
    //
    // 오류: 초기화 전 InvalidArgument, Shutdown 뒤 ShuttingDown, 다른 스레드 WrongThread, 범위 밖
    // priority InvalidArgument, 매니페스트에 없는 id NotFound(진단 MissingDependency, asset = id),
    // 할당 실패는 그 오류(진단 None — 로더 상태는 요청 전과 같다).
    Result<AssetLoadHandle> Request(const AssetLoadRequest& request,
                                    AssetDiagnostic* failure = nullptr) noexcept;

    // 경로 힌트로 에셋을 찾는다(caseless — AS 4.2절 키). 오류: 경로 규칙 위반 InvalidArgument,
    // 없으면 NotFound, 초기화 전 InvalidArgument, 다른 스레드 WrongThread, 할당 실패는 그 오류다.
    Result<AssetId> FindByPath(StringView path) const noexcept;

    // 매니페스트 항목의 대표 에셋(export 1) 타입이다(상주와 무관한 조회 — 로드 없이 타입을 본다,
    // 11.6절 FindByPath와 같은 읽기). 예: `auto type = loader.AssetType(id);`. 오류: 초기화 전
    // InvalidArgument, 다른 스레드 WrongThread, 매니페스트에 없는 id NotFound다.
    Result<TypeId> AssetType(AssetId asset) const noexcept;

    // 항목 표 읽기다(AS 22.4절 1 — 로더가 쓰는 항목 표. 원천 모드에서는 매니페스트 항목과 다르다).
    // 번호는 항목이 바뀌어도 그대로다. 초기화 전·다른 스레드에서 부르면
    // platform::Fatal이다(AssetManager 내부 조회 — 계약 위반).
    //   EntryCount: 표의 칸 수(빈 칸 포함).
    //   FindEntryIndex: asset의 칸 번호(없으면 AssetLoaderNoEntry).
    //   EntryAt: 칸의 항목(빈 칸이면 null). 다음 항목 바꾸기 전까지 유효하다.
    uint32 EntryCount() const noexcept;
    uint32 FindEntryIndex(AssetId asset) const noexcept;
    const CookedManifestEntry* EntryAt(uint32 index) const noexcept;

    // asset 칸의 바꾸기 상태다(위 표 읽기와 같은 전제 — 어기면 platform::Fatal).
    AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept;

    // 언어별 에셋 판 해석 표를 건다(Localization 6.5절 LZ5d3b — AssetManager::Initialize 전용
    // 내부 계약). 요청 해석이 Hard 의존 대상을 이 표로 바꾸고, 만든 단위가 구성 항목 의존 중 바뀐
    // 것을 (원본, 판) 쌍으로 쥐어 공개 때 import도 같은 판으로 잇는다. Request의 뿌리 id는 바꾸지
    // 않는다(부르는 쪽이 이미 바꿨다). table은 빌린다(이 로더보다 오래 산다 — 내용은 소유 스레드가
    // 요청 사이에 바꾼다). null이면 바꾸지 않는다(기본).
    //
    // 예: `loader.SetLocalizedRedirects(&redirects);`
    // 오류 없음. 초기화 전·다른 스레드에서 부르면 platform::Fatal이다(위 표 읽기와 같은 전제).
    void SetLocalizedRedirects(const LocalizedAssetRedirects* table) noexcept;

    // 항목 표 바꾸기 첫 단계다(AS 22.4절 1 — AssetManager::AddEntries 전용). add 항목을 덧붙이거나
    // 같은 id 칸을 덮고(같은 항목이면 무동작), remove id 칸을 빈 칸으로 만드는 묶음을 검증하고,
    // 확정에 쓸 메모리를 모두 잡아 로더 안에 준비 묶음으로 둔다. 표는 아직 바꾸지 않는다. 성공하면
    // 확정 뒤의 칸 수다. 이어서 CommitAddEntries나 AbandonAddEntries를 부른다. 그 사이 상태를
    // 바꾸는 다른 로더 호출(두 번째 Prepare 포함)은 platform::Fatal이다.
    //
    // 오류(판정 순서대로, 실패하면 아무것도 바뀌지 않는다): 초기화 전 InvalidArgument, 다른 스레드
    // WrongThread, 콜백 중 WrongContext, Shutdown 뒤 ShuttingDown → 항목 규칙 위반(진단
    // CorruptPackage)·묶음 안 id 중복·remove의 null id·add와 remove의 같은 id InvalidArgument, 표에
    // 없거나 빈 칸인 remove NotFound → Held·Draining 칸을 덮거나 뺌 Busy(진단 detail = 그 칸의
    // AssetEntryReplaceState 값) → Hard 의존·bundle 구성원이 남는 표·묶음에 없음, 남는 항목의
    // 대상을 remove InvalidArgument(진단 MissingDependency, asset = 참조자, related = 대상) → 경로
    // 키가 다른 id와 겹침 AlreadyExists(related = 그 id) → 확정용 할당 실패는 그 오류다. 판정에
    // 쓰는 임시 메모리의 할당 실패는 그 판정 자리에서 그 오류다(뒤 판정을 하지 않는다).
    Result<uint32> PrepareAddEntries(Span<const CookedManifestEntry> add,
                                     Span<const AssetId> remove,
                                     AssetDiagnostic* failure = nullptr) noexcept;

    // 준비 묶음을 표에 옮긴다(할당·실패 없음). 덮이거나 빠진 소유 항목은 여기서 놓는다. 준비 묶음이
    // 없으면 platform::Fatal이다.
    void CommitAddEntries() noexcept;

    // 준비 묶음을 버린다(표는 그대로). 준비 묶음이 없으면 platform::Fatal이다.
    void AbandonAddEntries() noexcept;

    // 요청 결과다. 오류: 잘못된·돌려준 handle StaleHandle, 다른 스레드 WrongThread.
    Result<AssetLoadStatus> Status(AssetLoadHandle handle) const noexcept;

    // Pending 요청의 우선순위를 올린다(내리는 값은 요청 기록만 바꾸고 단위는 그대로 — 단위
    // 우선순위는 올라가기만 한다). 끝난 요청이면 아무것도 하지 않는다. 오류:
    // StaleHandle·WrongThread·범위 밖 priority InvalidArgument.
    Result<void> SetPriority(AssetLoadHandle handle, LoadPriority priority) noexcept;

    // 요청 기록을 돌려준다(Pending이면 취소와 같다 — 관심을 놓는다). 오류: StaleHandle·WrongThread.
    Result<void> Release(AssetLoadHandle handle) noexcept;

    // 완료 처리 → 취소 확인 → 허가 → 공개(예산 안)를 한다.
    // 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread, Shutdown 뒤 ShuttingDown. 단위의
    // 실패는 그 요청들의 결과로 남고 Pump는 성공한다.
    Result<AssetLoaderPumpResult> Pump(const AssetLoaderPumpBudget& budget = {}) noexcept;

    // 완료 큐가 비지 않거나 진행 중 IO·worker가 없을 때까지 기다린다(시간 대기 없음 — 조건 변수).
    // 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread.
    Result<void> WaitForCompletions() noexcept;

    // 요청이 끝날 때까지 Pump·WaitForCompletions를 되풀이하고 결과를 준다(도구·시험·초기화 전용 —
    // 11.6절 11). site는 호출 지점 정적 문자열이다. 오류: "프레임 실행 중"이면 WrongContext,
    // StaleHandle·WrongThread, Shutdown 뒤 ShuttingDown.
    Result<AssetLoadStatus> WaitFor(AssetLoadHandle handle, const char* site) noexcept;

    // 로더 밖에서 기다리는 일(스트리밍 bulk — AS 20.6 14)을 동기 대기 기록에 남긴다. Begin이 준
    // 값을 기다린 뒤 End에 넘긴다. Begin의 오류: 초기화 전 InvalidArgument, WrongThread, 로더
    // callback 안 WrongContext, Shutdown 뒤 ShuttingDown. 실패하면 End를 부르지 않는다.
    Result<uint64> BeginSyncWait() const noexcept;
    void EndSyncWait(uint64 start, AssetId asset, const char* site) noexcept;

    // 상태 표를 채운다(out의 배열은 비우고 다시 채운다). 오류: WrongThread, 할당 실패.
    Result<void> Describe(AssetLoaderSnapshot& out) const noexcept;

    // 공개한 패키지를 찾는다(InstantiatePackages의 묶음 밖 import 해석). 없으면 NotFound, 다른
    // 스레드 WrongThread다.
    Result<ObjectHandle> FindPackage(AssetId asset) noexcept override;

    // 공개한 패키지 asset이 Hard로 기대는 에셋을 매니페스트 순서로 out 뒤에 붙인다. 언어별 판은
    // 로드할 때 실제로 이은 것이다(그 뒤 언어가 바뀌어도 같다 — Localization 6.5절). Pump
    // callback 안에서도 부를 수 있다. 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread,
    // 매니페스트에 없거나 공개되지 않음 NotFound, 할당 실패(out은 그대로).
    Result<void> AppendLoadedHardDependencies(AssetId asset, Array<AssetId>& out) const noexcept;

    // 마지막 호출 뒤 PostLoad까지 끝난 단위의 패키지를 끝난 순서대로 out 뒤에 붙이고 로더 쪽 목록을
    // 비운다(11.7절 2 — AssetManager가 상주 단위를 만든다. PostLoading 단위는 넘기지 않는다).
    // 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread, 콜백 중 WrongContext, 할당 실패는
    // 그 오류(목록과 out은 그대로).
    Result<void> TakePublished(Array<AssetLoaderPublished>& out) noexcept;

    // 진행 중(공개 전) 단위 가운데 공개된 패키지 asset에 Hard로 기대는 단위 수다(11.4절 "로드
    // 작업의 내부 보유" — 0이 아니면 그 패키지를 Discard하면 안 된다). 공개되지 않았으면 0이다.
    // 오류: 매니페스트에 없는 id NotFound, 초기화 전 InvalidArgument, 다른 스레드 WrongThread.
    Result<uint32> PublishedHolds(AssetId asset) const noexcept;

    // PostLoad까지 마친 공개 패키지들을 공개되지 않은 것으로 돌린다(11.7절 2 — AssetManager가 그
    // 단위의 Discard를 시작했다). 이후 같은 id의 Request는 새 로드, FindPackage는 NotFound, 해석은
    // 새 단위를 만든다. RootRef는 칸에 그대로 쥔다(ReleaseRetired가 놓는다). 모두 확인한 뒤에만
    // 바꾸고 할당하지 않는다. 오류: 매니페스트에 없는 id NotFound, 공개되지 않았거나 PostLoad
    // 중이거나 공개 보유가 남은 id· 같은 id 두 번은 InvalidArgument, 초기화 전 InvalidArgument,
    // 다른 스레드 WrongThread, 콜백 중 WrongContext, Shutdown 뒤 ShuttingDown.
    Result<void> RetirePublished(Span<const AssetId> assets) noexcept;

    // RetirePublished로 퇴출된 칸의 RootRef를 놓고 칸을 돌려준다(Discard를 마친 단위). 모두 확인한
    // 뒤에만 바꾼다. 오류: 퇴출 상태가 아닌 칸·같은 칸 두 번 InvalidArgument, 초기화 전
    // InvalidArgument, 다른 스레드 WrongThread, 콜백 중 WrongContext, 할당 실패는 그 오류(아무것도
    // 바꾸지 않는다).
    Result<void> ReleaseRetired(Span<const uint32> slots) noexcept;

    // Pending 요청을 ShuttingDown으로 끝내고 미공개 단위를 버린 뒤 진행 중 IO·worker를 기다리고
    // 공개한 패키지의 RootRef를 놓는다. 두 번째 호출은 아무것도 하지 않는다. 오류: WrongThread.
    Result<void> Shutdown() noexcept;

private:
    struct Impl;

    // 항목 표 읽기의 전제(초기화·소유 스레드)다. 어기면 platform::Fatal이다.
    void RequireEntryAccess() const noexcept;

    AssetLoaderConfig config_;
    Impl* impl_ = nullptr;
};

} // namespace rocks
