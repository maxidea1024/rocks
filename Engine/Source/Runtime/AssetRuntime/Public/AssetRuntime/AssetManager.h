#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/LocalizedAssetRedirects.h>
#include <AssetRuntime/StreamedBulk.h>
#include <Base/NumericLimits.h>
#include <Meta/LaneTransfer.h>
#include <Core/Function.h>
#include <Core/TypeKey.h>
#include <Object/ObjectRegistry.h>
#include <Object/ReferenceObserver.h>
#include <Task/TaskLane.h>

// 에셋 관리자다(Docs/Design/AssetSystem 11.1·11.4·11.7절). 에셋 객체 Registry와 로더를
// 소유하고, 요청 관심(LoadTicket)·상주 수명(AssetLease)·수명 범위(AssetScope)·미준비 대상
// 정책(RunWhenReady)을 준다. 상주 단위(Hard SCC)의 보유 수가 0이 되면 Pump가 Discard하고 로더가
// 패키지를 놓는다.
//
// 사용 예(엔진 프레임 — EngineAssets가 Pump를 부른다):
//   AssetManager assets(config);
//   REQUIRE(assets.Initialize());
//   auto ticket = assets.RequestAsset(AssetRequest{heroId});
//   auto callback = AssetReadyCallback::TryCreate(
//       allocator, [](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
//           /* 성공이면 lease를 쥐어 상주를 유지한다 */
//       });
//   (void)assets.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
//   assets.Pump();
//
// 스레드: 모든 함수는 Initialize를 부른 Game 스레드 전용이다(WrongThread). LoadTicket·AssetLease·
// DeferredCommand의 소멸은 어느 스레드에서도 된다(해제 큐 — Pump가 반영한다). AssetScope의 소멸은
// Game 스레드 전용이다.
namespace rocks {

class AssetManager;
class AssetScope;

// 요청이 기다리는 준비 수준이다(비트). Cpu는 객체 공개와 PostLoad까지다. Render는 계약이다
// (UnsupportedCapability — GPU 자원 준비는 렌더 단계가 정한다).
enum class ReadyMask : uint8 {
    Cpu = 1u << 0,
    Render = 1u << 1
};

// 아직 준비되지 않은 대상에 대한 명령의 정책이다(11.7절 9).
enum class NotReadyPolicy : uint8 {
    // 상주(PostLoad까지 끝남)가 아니면 NotReady를 돌려준다(기본).
    Fail,
    // Normal로 요청하고 준비되면 실행한다.
    Defer,
    // High로 요청(진행 중이면 승격)하고 준비되면 실행한다.
    PromoteAndDefer
};

// 에셋 요청이다(11.1절). expectedType이 null이 아니면 대표 에셋이 그 타입(IsA)이어야 한다(아니면
// TypeMismatch). scope가 있으면 그 scope의 수명에 묶인다(Revoke되면 ScopeClosed).
struct AssetRequest {
    AssetId id{};
    TypeId expectedType{};
    LoadPriority priority = LoadPriority::Normal;
    uint8 required = static_cast<uint8>(ReadyMask::Cpu);
    CancelToken cancel;
    AssetScope* scope = nullptr;
};

// 상주 수명 하나다(move-only). 쥐고 있는 동안 그 에셋의 상주 단위는 Discard되지 않는다. 소멸은
// 어느 스레드에서도 되며 다음 Pump가 반영한다. scope Revoke·Shutdown으로 회수된 lease는 비어 있는
// 것처럼 행동한다(IsValid false — 소멸은 무동작).
class ROCKS_ASSETRUNTIME_API AssetLease {
public:
    AssetLease() noexcept = default;
    AssetLease(AssetLease&& other) noexcept;
    AssetLease& operator=(AssetLease&& other) noexcept;
    AssetLease(const AssetLease&) = delete;
    AssetLease& operator=(const AssetLease&) = delete;
    ~AssetLease();

    // 쥐고 있는 lease인지다(Game 스레드에서 읽는다 — 회수된 lease는 false).
    bool IsValid() const noexcept;
    AssetId Asset() const noexcept;
    // 대표 에셋 객체다(에셋 객체 Registry — AssetManager::With 안에서 쓴다).
    ObjectHandle Object() const noexcept;
    ObjectHandle Package() const noexcept;

private:
    friend class AssetManager;

    AssetLease(AssetManager* manager, uint32 slot, uint32 generation) noexcept
        : manager_(manager), slot_(slot), generation_(generation) {
    }

    void Drop() noexcept;

    AssetManager* manager_ = nullptr;
    uint32 slot_ = 0;
    uint32 generation_ = 0;
};

// 요청 관심 하나다(move-only, 11.1절). 쥐고 있는 동안 로드가 진행되고, 끝난 뒤에도 상주를 붙잡는다.
// 놓으면(소멸) 진행 중 요청은 취소되고 등록된 callback은 Cancelled를 한 번 받는다.
class ROCKS_ASSETRUNTIME_API LoadTicket {
public:
    LoadTicket() noexcept = default;
    LoadTicket(LoadTicket&& other) noexcept;
    LoadTicket& operator=(LoadTicket&& other) noexcept;
    LoadTicket(const LoadTicket&) = delete;
    LoadTicket& operator=(const LoadTicket&) = delete;
    ~LoadTicket();

    bool IsValid() const noexcept {
        return manager_ != nullptr;
    }

private:
    friend class AssetManager;

    LoadTicket(AssetManager* manager, uint32 slot, uint32 generation) noexcept
        : manager_(manager), slot_(slot), generation_(generation) {
    }

    void Drop() noexcept;

    AssetManager* manager_ = nullptr;
    uint32 slot_ = 0;
    uint32 generation_ = 0;
};

// RunWhenReady가 돌려주는 보류 명령 handle이다(move-only). 놓아도 명령은 취소되지 않는다(취소는
// AssetManager::Cancel). 소멸은 어느 스레드에서도 된다.
class ROCKS_ASSETRUNTIME_API DeferredCommand {
public:
    DeferredCommand() noexcept = default;
    DeferredCommand(DeferredCommand&& other) noexcept;
    DeferredCommand& operator=(DeferredCommand&& other) noexcept;
    DeferredCommand(const DeferredCommand&) = delete;
    DeferredCommand& operator=(const DeferredCommand&) = delete;
    ~DeferredCommand();

    bool IsValid() const noexcept {
        return manager_ != nullptr;
    }

private:
    friend class AssetManager;

    DeferredCommand(AssetManager* manager, uint32 slot, uint32 generation) noexcept
        : manager_(manager), slot_(slot), generation_(generation) {
    }

    void Drop() noexcept;

    AssetManager* manager_ = nullptr;
    uint32 slot_ = 0;
    uint32 generation_ = 0;
};

// 수명 범위다(Tryout·World — 11.1절, move-only). Revoke(또는 소멸) 뒤 그 scope의 새 요청은
// ScopeClosed이고, 그 scope의 티켓·lease·보류 명령은 회수된다. Game 스레드에서만 소멸한다.
class ROCKS_ASSETRUNTIME_API AssetScope {
public:
    AssetScope() noexcept = default;
    AssetScope(AssetScope&& other) noexcept;
    AssetScope& operator=(AssetScope&& other) noexcept;
    AssetScope(const AssetScope&) = delete;
    AssetScope& operator=(const AssetScope&) = delete;
    ~AssetScope();

    bool IsValid() const noexcept {
        return manager_ != nullptr;
    }

    // 회수한다(두 번째부터는 무동작). 오류: WrongThread, 무효 scope InvalidArgument.
    Result<void> Revoke() noexcept;

private:
    friend class AssetManager;

    AssetScope(AssetManager* manager, uint32 index, uint32 generation) noexcept
        : manager_(manager), index_(index), generation_(generation) {
    }

    // 소멸과 같다(Revoke 뒤 칸을 돌려준다).
    void Close() noexcept;

    AssetManager* manager_ = nullptr;
    uint32 index_ = 0;
    uint32 generation_ = 0;
};

// 준비 callback이다. 실패면 lease 자리에 오류가, diagnostic에 로더 진단(없으면 빈 값)이 온다.
// PrimaryAsset과 지정 bundle 구성원의 lease 묶음이다(bundle lease — 11.4절 정책, 11.7절 10). 쥐고
// 있는 동안 모두 상주한다. 소멸은 어느 스레드에서도 된다(안의 lease가 해제 큐로 간다).
class PrimaryAssetLease {
public:
    explicit PrimaryAssetLease(Allocator& allocator) noexcept : leases_(allocator) {
    }

    PrimaryAssetLease(PrimaryAssetLease&&) noexcept = default;
    PrimaryAssetLease& operator=(PrimaryAssetLease&&) noexcept = default;
    PrimaryAssetLease(const PrimaryAssetLease&) = delete;
    PrimaryAssetLease& operator=(const PrimaryAssetLease&) = delete;

    // 대표 에셋이 먼저이고 그다음 구성원이 (원본) AssetId 순이다(언어별 판으로 바뀐 구성원은
    // Asset()이 판이고 자리는 원본 순 — SetAssetCulture).
    Span<const AssetLease> Leases() const noexcept {
        return leases_.View();
    }

private:
    friend class AssetManager;

    Array<AssetLease> leases_;
};

// LoadPrimaryAsset의 묶음 티켓이다(move-only). 놓으면 구성 요청이 모두 취소되고 등록된 callback은
// Cancelled를 한 번 받는다. 소멸은 어느 스레드에서도 된다.
class ROCKS_ASSETRUNTIME_API PrimaryAssetTicket {
public:
    PrimaryAssetTicket() noexcept = default;
    PrimaryAssetTicket(PrimaryAssetTicket&& other) noexcept;
    PrimaryAssetTicket& operator=(PrimaryAssetTicket&& other) noexcept;
    PrimaryAssetTicket(const PrimaryAssetTicket&) = delete;
    PrimaryAssetTicket& operator=(const PrimaryAssetTicket&) = delete;
    ~PrimaryAssetTicket();

    bool IsValid() const noexcept {
        return manager_ != nullptr;
    }

private:
    friend class AssetManager;

    PrimaryAssetTicket(AssetManager* manager, uint32 slot, uint32 generation) noexcept
        : manager_(manager), slot_(slot), generation_(generation) {
    }

    void Drop() noexcept;

    AssetManager* manager_ = nullptr;
    uint32 slot_ = 0;
    uint32 generation_ = 0;
};

// 매니페스트로 셈한 용량이다(EstimatePrimaryAsset — 계획 §24.2 용량 audit).
struct AssetFootprint {
    uint32 packages = 0;
    uint64 packageBytes = 0;
    // 패키지 안 bulk(상주)만이다 — sidecar(스트리밍 bulk)는 sidecarBytes로 따로 센다(AS 20.1 7).
    uint64 bulkRawBytes = 0;
    uint64 sidecarBytes = 0;
    // 선택 sidecar 합이다(AS 21.1 5 — 따로 설치하는 파일이라 없을 수 있다).
    uint64 optionalSidecarBytes = 0;
};

using AssetReadyCallback = Function<void(Result<AssetLease>, const AssetDiagnostic&)>;
// PrimaryAsset 준비 callback이다. 실패면 처음 실패(대표 먼저, 그다음 구성원 AssetId 순)의 오류와
// 진단이 온다.
using PrimaryReadyCallback = Function<void(Result<PrimaryAssetLease>, const AssetDiagnostic&)>;
// 에셋을 다시 요청해도 되는 때를 알리는 callback이다(AssetManager::NotifyWhenReplaceable).
using AssetReplaceableCallback = Function<void()>;
using DeferredRun = Function<void(const AssetLease&)>;
using DeferredFail = Function<void(ErrorCode, const AssetDiagnostic&)>;

// 동시에 살아 있을 수 있는 handle 객체(티켓·lease·보류 명령·묶음 티켓) 수 상한이다(11.7절 6 —
// 슬롯 블록 256칸 × 블록 테이블 4096). 넘는 요청·lease는 CapacityExceeded다(callback·보류 명령은 그
// 오류를 받는다). 소멸한 handle의 칸은 다음 Pump가 회수한다.
inline constexpr uint32 AssetManagerMaxLiveHandles = 256u * 4096u;

struct AssetManagerConfig {
    // 기본 허용 보류 명령 수다(11.7절 9).
    static constexpr uint32 DefaultMaxDeferredCommands = 4096;

    // 로더 설정이다. registry는 비워 둔다(AssetManager가 에셋 객체 Registry를 만들어 넣는다).
    AssetLoaderConfig loader;
    // 에셋 객체 Registry의 문맥 id와 설정이다(policy·referenceObserver는 AssetManager가 정한다).
    ContextId registryContext{};
    RegistryOptions registryOptions;
    // 관찰자 키 상한이다(ReferenceObserver::DefaultMaxKeys).
    usize observerMaxKeys = ReferenceObserver::DefaultMaxKeys;
    uint32 maxDeferredCommands = DefaultMaxDeferredCommands;
    // 스트리밍 bulk 범위 IO다(AS 20.6 1 — null이면 OpenStreamedBulk가 Unsupported). 쓰려면 로더
    // worker(loader.worker)가 있어야 한다. 이 객체보다 오래 살아야 한다.
    StreamedBulkIo* streamedIo = nullptr;
    // 진행 IO 수 상한이다(0은 InvalidArgument).
    uint32 streamedMaxInFlight = StreamedBulkMaxInFlight;
    // 패키지 준비자다(AS 22.4절 2 — 에디터 소스 모드, 빌림·이 객체보다 오래 산다). null이면
    // 매니페스트 모드(지금과 같다). 있으면 상주·진행 중이 아닌 대상을 요청 앞에서 준비하고
    // FindByPath·AssetType·PrimaryAsset 판정을 이것에 먼저 묻는다.
    AssetPackagePreparer* preparer = nullptr;
};

struct AssetManagerPumpBudget {
    static constexpr uint32 UnlimitedDiscards = NumericLimits<uint32>::Max();

    AssetLoaderPumpBudget loader;
    // 한 Pump의 패키지 Discard 수 상한이다(11.7절 3).
    uint32 maxDiscards = UnlimitedDiscards;
};

struct AssetManagerPumpResult {
    AssetLoaderPumpResult loader;
    uint32 residentUnitsCreated = 0;
    uint32 discardedPackages = 0;
    // Discard를 마치고 로더 RootRef를 놓은 패키지 수다(11.7절 3 Discarding). 이 Pump 뒤 Registry
    // GC가 그 객체를 회수할 수 있다 — Discard만 하고 RootRef를 아직 쥔 패키지는 회수할 수 없으므로
    // GC를 거는 쪽은 이 값을 본다(RootRef 반환 할당이 실패해 다음 Pump가 다시 할 때도 그 Pump에서
    // 센다).
    uint32 releasedPackages = 0;
    // RefreshAssets로 지난 판이 된 패키지 수다(가리키는 쪽 포함 — AS 22.9절).
    uint32 supersededPackages = 0;
    uint32 callbacks = 0;
    uint32 deferredCommands = 0;
};

// 상주 단위의 상태다(11.7절 3).
enum class ResidentUnitState : uint8 {
    Resident,
    Closing,
    Discarding
};

struct AssetManagerUnitInfo {
    // 구성 에셋은 AssetManagerSnapshot::unitAssets[firstAsset, firstAsset + assetCount)다.
    uint32 firstAsset = 0;
    uint32 assetCount = 0;
    // 그 가운데 지난 판(RefreshAssets — id로 찾을 수 없고 보유가 끝나기를 기다린다)의 수다.
    uint32 supersededCount = 0;
    ResidentUnitState state = ResidentUnitState::Resident;
    // 보유 내역(11.7절 3): 티켓 관심·lease·보류 명령, 로더 공개 보유, 다른 단위에서 오는 간선.
    uint64 tickets = 0;
    uint64 leases = 0;
    uint64 deferred = 0;
    uint64 loaderHolds = 0;
    int64 inboundEdges = 0;
};

struct AssetManagerSnapshot {
    explicit AssetManagerSnapshot(Allocator& allocator) noexcept
        : loader(allocator), units(allocator), unitAssets(allocator) {
    }

    AssetLoaderSnapshot loader;
    Array<AssetManagerUnitInfo> units;
    Array<AssetId> unitAssets;
    uint32 liveTickets = 0;
    uint32 liveLeases = 0;
    uint32 deferredCommands = 0;
    // Discarding 단위로 생긴 새 하드 간선 수다(11.7절 3 한계 — 0이 아니면 Destroyed를 가리킨다).
    uint64 lateEdgesIntoDiscarding = 0;
    // 준비 중(Preparing) 티켓 수와 LoadBlocking이 준비를 기다린 횟수·시간(로더 시계 ns)이다(AS
    // 22.4절 2 — 로더 동기 대기 기록은 그 뒤의 로더 대기만이다).
    uint32 preparingTickets = 0;
    uint64 prepareWaits = 0;
    uint64 prepareWaitNanoseconds = 0;
};

// NotifyWhenReplaceable이 이만큼의 Pump를 넘게 기다리면 Warning을 남긴다(60 Hz에서 10초).
inline constexpr uint32 ReplaceableWarningPumps = 600;

// Discard 통지 관찰자 수 상한이다(11.7절 15 — 넘으면 AddDiscardObserver가 CapacityExceeded).
inline constexpr uint32 MaxAssetDiscardObservers = 64;

// 상주 단위 Discard 통지 관찰자다(11.7절 15). assets는 Discard를 시작한 단위의 구성 AssetId이고
// 관찰자 안에서만 유효하다. Game 스레드, Pump 안에서 OnReady callback과 같은 문맥으로 불린다(Pump·
// LoadBlocking·Shutdown·관찰자 등록·해제는 WrongContext, 요청은 된다).
using AssetDiscardObserver = void (*)(Span<const AssetId> assets, void* user) noexcept;

// AddDiscardObserver가 준 관찰자 id다(0은 없음 — 해제는 이 값으로 한다).
struct AssetDiscardObserverId {
    uint64 value = 0;
};

class ROCKS_ASSETRUNTIME_API AssetManager final {
public:
    explicit AssetManager(const AssetManagerConfig& config) noexcept;
    // Shutdown하지 않았으면 Shutdown한다. 살아 있는 lease·티켓·보류 명령 handle 객체가 남아 있으면
    // platform::Fatal이다(11.7절 6 — 종료 순서 World → lease·scope → AssetManager 위반).
    ~AssetManager();
    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    // 에셋 객체 Registry와 로더를 만들고 초기화한다. 이 함수를 부른 스레드가 소유 스레드다.
    // 오류: 설정 오류 InvalidArgument, 로더 초기화 오류(진단 포함), 두 번째 호출 InvalidArgument.
    Result<void> Initialize(AssetDiagnostic* failure = nullptr) noexcept;

    // AssetManager가 소유한 에셋 객체 Registry다(Initialize 뒤, 소유 스레드). 객체 읽기·필드 쓰기·
    // 하드 참조 편집과 상주 패키지 안 생성 트랜잭션은 된다(간선 변화는 계수된다). 넘겨받은 패키지와
    // 그 객체의 수명 변경(Discard·RequestDestroy·패키지 RootRef 조작)은 계약 위반이다(11.7절 1).
    ObjectRegistry& Registry() noexcept;
    // AssetManager가 소유한 로더다(Initialize 뒤, 소유 스레드). 조회(FindPackage·FindByPath·Status·
    // Describe·PublishedHolds)만 한다. 요청·해제·우선순위·Pump·WaitFor·Shutdown·넘겨받기 API를
    // 직접 부르는 것은 계약 위반이다 — 티켓·상주 단위 계수를 우회한다(11.7절 1).
    AssetLoader& Loader() noexcept;

    // 경로 힌트(대소문자 무시)의 AssetId와 에셋 타입이다(로드 없이 — AS 22.4절 2). 준비자가 있으면
    // 준비자 답(색인 — 지운 에셋·옮긴 경로를 바로 반영), 없으면 로더 테이블 답이다. 예:
    //   auto id = manager.FindByPath("/Game/Rock");
    // 오류: 초기화 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 없으면 NotFound.
    // EditorOnly 클래스 에셋도 AssetType은 색인 타입을 준다(로드 요청만 InvalidArgument).
    Result<AssetId> FindByPath(StringView path) const noexcept;
    Result<TypeId> AssetType(AssetId asset) const noexcept;

    // 저장하지 않은 파생 에셋 레시피의 창구다(AS 24.7절). 매니페스트 모드(게임)와 초기화 전,
    // Shutdown 뒤에는 null이다. 준 값은 준비자가 사는 동안 유효하다. 소유 스레드에서만 부른다.
    DerivedAssetRecipes* DerivedRecipes() noexcept;
    // 로더 표에 있는 에셋의 논리 경로다(진단과 화면 표시용 — 영속 참조는 AssetId다). 준비자가
    // 있으면 로드한 적이 있는 에셋만 답하고, 그 뒤 옮긴 에셋은 다시 로드할 때까지 옛 경로다. 글은
    // 다음 항목 바꾸기(AddEntries·Pump)까지 유효하다. 예:
    //   auto path = manager.PathOf(clip);   // "/Game/Audio/Footstep"
    // 오류: 초기화 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 없으면 NotFound.
    Result<StringView> PathOf(AssetId asset) const noexcept;

    // 수명 범위를 만든다. 오류: WrongThread, Shutdown 뒤 ShuttingDown, 할당 실패.
    Result<AssetScope> CreateScope() noexcept;

    // 요청을 내고 티켓을 준다(11.7절 5). 대상이 이미 상주면 그 자리에서 보유를 1 올린다(revive).
    // 오류: WrongThread, Shutdown 뒤 ShuttingDown, Revoke된 scope ScopeClosed, required의 Render
    // UnsupportedCapability, 잘못된 priority·required InvalidArgument, 로더 Request
    // 오류(매니페스트에 없는 id NotFound 등 — 진단 포함), 슬롯 상한 CapacityExceeded, 할당 실패.
    Result<LoadTicket> RequestAsset(const AssetRequest& request,
                                    AssetDiagnostic* failure = nullptr) noexcept;

    // 티켓의 준비 callback을 등록한다(11.7절 5). 끝나면 다음 Pump에서 정확히 한 번 부른다. lane은
    // Task 모듈의 TaskLane이고 이번 엔진은 Game만 된다(Game 스레드 하나 — 11.1절).
    // 오류: WrongThread, Shutdown 뒤(종료 전달 안 포함) ShuttingDown, 무효 티켓 StaleHandle, 이미
    // 등록 AlreadyRegistered, lane이 Game이 아니면 Unsupported, 빈 callback InvalidArgument.
    // 실패하면 callback은 등록되지 않고 caller에 남는다.
    Result<void> OnReady(LoadTicket& ticket, TaskLane lane, AssetReadyCallback&& callback) noexcept;

    // 끝나지 않은 요청의 우선순위를 바꾼다(Docs/Design/WorldStreaming 4.3.1절). 올리면 의존
    // 패키지까지 앞당긴다. 쿠킹 준비 중이면 준비 순서도 바꾼다(AssetPackagePreparer::SetPriority).
    // 로더의 패키지 우선순위는 올라가기만 하므로, 내리는 값은 아직 로더에 넘기지 않은(쿠킹 준비 중)
    // 요청에만 듣는다. 끝난 요청이면 아무것도 하지 않는다.
    //
    // 사용 예(플레이어가 다가온 구역을 먼저 읽는다):
    //   (void)assets.SetPriority(ticket, LoadPriority::High);
    //
    // 오류: WrongThread, Shutdown 뒤 ShuttingDown, 무효 티켓 StaleHandle, 범위 밖 priority
    // InvalidArgument, 로더·준비자 callback 안 WrongContext.
    Result<void> SetPriority(const LoadTicket& ticket, LoadPriority priority) noexcept;

    // 지금 LoadBlocking을 부를 수 있는 자리인지다. 여러 단계를 이어 기다리는 쪽이 시작하기 전에
    // 본다. 오류: 다른 스레드 WrongThread, 프레임 실행 중·callback 안 WrongContext, Shutdown 뒤
    // ShuttingDown.
    //
    // 사용 예:
    //   if (auto allowed = assets.CheckBlocking(); !allowed) { return allowed; }
    Result<void> CheckBlocking() const noexcept;

    // 결과가 나올 때까지 동기로 기다려 lease를 준다(도구·시험·초기화·맵 열기 전용 — 11.7절 8).
    // 오류: 프레임 실행 중(AssetLoaderConfig::inFrame — 엔진에서는 열린 EngineBlockingSection
    // 밖)·callback 안 WrongContext, RequestAsset의 오류, 로드 실패(오류·진단).
    Result<AssetLease> LoadBlocking(const AssetRequest& request, const char* site,
                                    AssetDiagnostic* failure = nullptr) noexcept;

    // lease를 하나 더 만든다(같은 상주 단위 — 11.7절 14, 렌더 lane이 GPU 완료까지 쥐는 사본 등).
    // 복제본은 scope가 없어 원본 scope Revoke와 무관하게 상주를 붙잡는다(놓은 뒤 다음 Pump에서
    // 풀린다). Game 스레드. 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown,
    // 회수·무효·다른 AssetManager의 lease StaleHandle, 할당 실패.
    //
    // 사용 예:
    //   auto copy = manager.DuplicateLease(lease);
    //   if (copy) { renderPacket.lease = Move(copy.Value()); }
    Result<AssetLease> DuplicateLease(const AssetLease& lease) noexcept;

    // 이미 상주(Resident·Closing)인 asset에 scope 없는 lease를 만든다(11.7절 16 — 로드를 시작하지
    // 않는다). 상주가 보장된 대상(레벨 lease의 Hard 의존 등)을 티켓 없이 쥘 때 쓴다. Closing
    // 단위에서 얻으면 다음 Pump가 단위를 되살린다. Game 스레드. 오류: 시작 전 InvalidArgument,
    // WrongThread, Shutdown 뒤 ShuttingDown, 매니페스트에 없음 NotFound, 상주가 아님 NotReady,
    // 할당 실패.
    //
    // 사용 예(레벨 배치 펼치기 — prefab은 레벨의 Hard 의존이라 상주다):
    //   auto lease = manager.AcquireResidentLease(prefab);
    //   if (!lease) { return lease.Error(); }
    Result<AssetLease> AcquireResidentLease(AssetId asset) noexcept;

    // 이미 상주(Resident·Closing)인 asset 안의 객체다(11.7절 18 — UE FSoftObjectPtr::Get). 로드를
    // 시작하지 않고 상주를 붙잡지도 않는다. objectPath가 비었으면 대표 객체다. 받은 handle은
    // Registry()의 것이고 다음 Pump 뒤에는 회수되었을 수 있다. 오래 쥐려면 AcquireResidentLease를
    // 쓴다. Game 스레드.
    //
    // 사용 예:
    //   auto found = manager.FindLoadedObject(reference.asset, reference.objectPath.View());
    //   if (!found) { return; }  // 아직 로드되지 않았다
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 매니페스트나 패키지에
    // 없음 NotFound, 상주가 아님 NotReady, ObjectRegistry::FindObject의 오류.
    Result<ObjectHandle> FindLoadedObject(AssetId asset, StringView objectPath) const noexcept;

    // lease의 에셋이 직접 Hard로 기대는 상주 에셋의 lease(scope 없음)를 매니페스트 순서로 out
    // 뒤에 붙인다(로드를 시작하지 않는다). 지난 판(RefreshAssets)의 lease면 그 판이 지금 가리키는
    // 패키지들이고 순서는 정하지 않는다. 언어별 판은 lease의 에셋을 로드할 때 실제로 이은
    // 것이다 — 그 뒤 SetAssetCulture로 언어가 바뀌면 AcquireResidentLease(원본)는 다른 판을
    // 찾지만 이 함수는 그렇지 않다. 로드한 에셋이 닿는 데이터를 올리는 데 쓴다(오디오 준비 —
    // Docs/Design/AudioSystem 3.60.4절). Pump callback 안에서도 부를 수 있다. Game 스레드.
    //
    // 사용 예:
    //   Array<AssetLease> direct(allocator);
    //   auto listed = manager.AppendLoadedHardDependencies(lease, direct);
    //   if (!listed) { return listed; }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 회수·무효 lease
    // StaleHandle, 할당 실패. 실패하면 out은 부르기 전과 같다.
    Result<void> AppendLoadedHardDependencies(const AssetLease& lease,
                                              Array<AssetLease>& out) noexcept;

    // 대상이 준비되면 run을, 실패하면 fail을 Pump에서 정확히 한 번 부른다(11.7절 9).
    // 오류: Fail 정책이고 상주가 아니면 NotReady(run·fail 모두 부르지 않는다), Revoke된 scope
    // ScopeClosed, 보류 큐 상한 CapacityExceeded, RequestAsset의 오류, 빈 함수 InvalidArgument.
    Result<DeferredCommand> RunWhenReady(AssetId asset, NotReadyPolicy policy, AssetScope* scope,
                                         DeferredRun&& run, DeferredFail&& fail) noexcept;

    // PrimaryAsset asset에 name bundle이 있는지다(이름은 caseless). 구성원이 없는 bundle은 쿠킹
    // 매니페스트에 남지 않으므로, 어느 이름이 있을지 모르면 LoadPrimaryAsset 전에 이것으로 고른다.
    // 이미 메모리에 있는지는 보지 않는다.
    //
    // 예:
    //   auto client = manager.HasBundle(feature, "Client");
    //   if (client && client.Value()) { /* bundles에 "Client"를 넣는다 */ }
    //
    // 오류: PrimaryAsset이 아닌 항목 InvalidArgument, 매니페스트(준비자가 있으면 색인)에 없는 id
    // NotFound, 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 할당 실패.
    Result<bool> HasBundle(AssetId asset, StringView name) const noexcept;

    // 대표 타입이 type이거나 그 등록된 파생인 PrimaryAsset을 모두 out에 AssetId 순으로 붙인다(UE
    // UAssetManager::GetPrimaryAssetIdList). 로드하지 않는다. 쿠킹한 게임은 매니페스트를, 준비자가
    // 있으면 색인을 본다. 색인에는 쿠킹에서 빼는 에셋(neverCook 폴더 등)도 있어 에디터의 목록이 더
    // 클 수 있다. 언어별 판도 PrimaryAsset이면 따로 나온다(SourceAssetOf로 가른다).
    // 실패하면 out은 그대로다.
    //
    // 예:
    //   Array<AssetId> cues(allocator);
    //   if (auto listed = manager.ListPrimaryAssets(TypeIdOf<AbilityCue>(), cues); !listed) { ... }
    //
    // 오류: type이 0이거나 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 할당
    // 실패, 타입 조회의 오류.
    Result<void> ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept;

    // PrimaryAsset과 지정 bundle 구성원을 요청한다(11.7절 10, UE UAssetManager::LoadPrimaryAsset).
    // bundle 이름은 caseless로 찾고 bundle 사이 구성원 중복은 한 번만 요청한다. 오류:
    // PrimaryAsset이 아닌 항목 InvalidArgument, 없는 bundle 이름 NotFound(진단 asset = 대표),
    // 매니페스트에 없는 id NotFound, Revoke된 scope ScopeClosed, 그 밖은 RequestAsset과 같다.
    Result<PrimaryAssetTicket> LoadPrimaryAsset(AssetId asset, Span<const StringView> bundles,
                                                LoadPriority priority = LoadPriority::Normal,
                                                AssetScope* scope = nullptr,
                                                AssetDiagnostic* failure = nullptr) noexcept;

    // LoadPrimaryAsset의 결과가 나올 때까지 기다려 묶음 lease를 준다(시작·도구·시험 전용 —
    // LoadBlocking과 같은 자리에서만 된다). site는 동기 대기 기록에 남는 정적 문자열이다.
    //
    // 사용 예:
    //   const StringView bundles[] = {"Client"};
    //   auto lease = manager.LoadPrimaryBlocking(feature, bundles, "GameFeatures.Start");
    //
    // 오류: LoadBlocking의 자리 오류(WrongThread·WrongContext·ShuttingDown), LoadPrimaryAsset의
    // 인자 오류, 구성원의 처음 로드 실패(오류·진단 — 대표 먼저, 그다음 AssetId 순).
    Result<PrimaryAssetLease> LoadPrimaryBlocking(AssetId asset, Span<const StringView> bundles,
                                                  const char* site,
                                                  AssetDiagnostic* failure = nullptr) noexcept;

    // 묶음 티켓의 준비 callback이다(구성 요청이 모두 끝나면 다음 Pump에서 한 번). 오류는 티켓
    // OnReady와 같다.
    Result<void> OnReady(PrimaryAssetTicket& ticket, TaskLane lane,
                         PrimaryReadyCallback&& callback) noexcept;

    // 대표·지정 bundle 구성원의 Hard 전이 폐포에 대한 매니페스트 packageBytes·bulkRawBytes·
    // sidecarBytes·optionalSidecarBytes 합이다(로드하지 않는다). 오류는 LoadPrimaryAsset의 인자
    // 오류와 같고, 할당 실패는 그 오류다.
    Result<AssetFootprint> EstimatePrimaryAsset(AssetId asset,
                                                Span<const StringView> bundles) const noexcept;

    // lease가 가리키는 에셋 패키지의 스트리밍 bulk(sidecar·선택 sidecar) 하나를 연다(AS 20.6 3·21.1
    // 5 — IO 없음, 첫 Read가 worker에서 파일을 연다). 선택 payload는 로드 때 정한 가용 상태가
    // Absent면 NotFound, Corrupt면 CorruptData다. 손잡이는 패키지가 아니라 계수된 sidecar 파일을
    // 쥐어 lease 반납 뒤에도 읽는다. AssetManager 파괴 전에 놓아야 한다.
    //
    // 사용 예:
    //   auto bulk = manager.OpenStreamedBulk(lease, clip->payload);
    //   if (bulk) { auto handle = bulk.Value().Read(0, buffer.View(), BulkReadPriority::Normal,
    //                                               OnLoaded, &state); }
    //
    // 오류(검사 순서): WrongThread, Shutdown 뒤 ShuttingDown, 범위 IO 없음 Unsupported, 회수·무효
    // lease StaleHandle, 빈 ref InvalidArgument, 없는 bulkId NotFound, 다른 값 TypeMismatch, 패키지
    // 안 bulk Unsupported, 선택 payload Absent NotFound·Corrupt CorruptData, 할당 실패.
    Result<StreamedBulk> OpenStreamedBulk(const AssetLease& lease, const BulkDataRef& ref) noexcept;

    // 보류 명령을 취소한다(fail에 Cancelled를 다음 Pump에서 한 번). 이미 끝났으면 무동작.
    // 오류: WrongThread, 무효 handle StaleHandle.
    Result<void> Cancel(DeferredCommand& command) noexcept;

    // lease의 에셋 문맥 접근 범위를 열고 fn(대표 에셋)을 부른다. 오류: WrongThread, 회수·무효 lease
    // StaleHandle.
    template <class Fn>
    Result<void> With(const AssetLease& lease, Fn&& fn) noexcept {
        auto opened = BeginWith(lease);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        ObjectAccessScope scope(opened.Value());
        fn(lease.Object());
        return Result<void>::Success();
    }

    // 상주 단위 Discard 통지 관찰자를 등록한다(11.7절 15). 에셋 lease를 쥐지 않는 파생 캐시(해석된
    // 프리팹 원형 등)가 상주가 끝났거나 지난 판이 된 에셋의 항목을 버리는 데 쓴다. Pump가 단위의
    // Discard를 시작하면(Closing → Discarding) 그 단위의 구성 AssetId로, RefreshAssets가 패키지를
    // 지난 판으로 바꾸면 그 집합의 AssetId로 관찰자마다 한 번, 등록 순서로 부른다. 그래서 바꾼
    // 에셋은 두 번 온다(지난 판이 될 때와 그 판이 내려갈 때 — 22.9절).
    // Shutdown은 통지하지 않는다 — Shutdown 전에 해제한다. user는 관찰자를 해제할 때까지 살아야
    // 한다. Game 스레드, Pump·callback 밖에서 부른다.
    //
    // 사용 예:
    //   auto id = manager.AddDiscardObserver(
    //       [](Span<const AssetId> assets, void* user) noexcept {
    //           for (const AssetId asset : assets) { static_cast<Cache*>(user)->Forget(asset); }
    //       },
    //       &cache);
    //   if (!id) { return Result<void>::Failure(id.Error()); }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, callback·관찰자 안 WrongContext, Shutdown 뒤
    // ShuttingDown, null 관찰자 InvalidArgument, MaxAssetDiscardObservers를 넘으면
    // CapacityExceeded.
    Result<AssetDiscardObserverId> AddDiscardObserver(AssetDiscardObserver observer,
                                                      void* user) noexcept;

    // 관찰자를 해제한다(이 호출 뒤로는 부르지 않는다). Shutdown 뒤에는 아무것도 하지 않고 성공한다.
    // 오류: 시작 전 InvalidArgument, WrongThread, callback·관찰자 안 WrongContext, 없는(이미
    // 해제한) id NotFound.
    Result<void> RemoveDiscardObserver(AssetDiscardObserverId id) noexcept;

    // asset을 지금 요청하면 에셋 원천이 새로 준비하는지다(AssetSystem 22.4절). 상주하거나 읽는
    // 중이면 요청이 지금 있는 것을 돌려주므로 거짓이다. 같은 에셋을 준비 중인 티켓이 있어도 그
    // 준비가 옛 내용일 수 있어 거짓이다(다른 에셋의 준비에 딸린 것은 알지 못한다). 파일을 바꿔
    // 저장한 에셋을 다시 읽을 때 본다. 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤
    // ShuttingDown.
    Result<bool> IsReplaceable(AssetId asset) const noexcept;

    // asset의 새 판을 기다리는 NotifyWhenReplaceable이 아직 남았는지다. 참이면 상주한 판은 곧
    // 버릴 옛것이므로, 새로 쓰기 시작하는 쪽도 상주 lease를 얻지 말고 함께 기다린다.
    //
    // 예:
    //   const auto pending = manager.IsReplacementPending(asset);
    //   if (pending && pending.Value()) { return WaitForNewVersion(asset); }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown.
    Result<bool> IsReplacementPending(AssetId asset) const noexcept;

    // IsReplaceable(asset)이 참이 된 첫 Pump에서 callback을 한 번 부른다(지금 참이어도 다음
    // Pump다). 쥔 쪽이 모두 lease를 놓을 때까지 기다린다. ReplaceableWarningPumps번을 넘기면
    // Warning을 에셋마다 한 번 남긴다. 같은 에셋을 기다리던 callback은 같은 Pump에서 모두 불린다.
    // callback 안에서 바로 요청하면 새 판이 온다. 그만 기다리는 방법은 없다. 쓸모없어진 callback은
    // 스스로 무시한다. Shutdown은 부르지 않고 버린다. callback 안에서도 부를 수 있다.
    //
    // 예:
    //   lease = AssetLease();   // 저장한 에셋의 옛 판을 놓는다
    //   auto callback = AssetReplaceableCallback::TryCreate(allocator, [inbox]() noexcept {
    //       if (inbox->owner != nullptr) { inbox->owner->RequestAgain(); }
    //   });
    //   (void)manager.NotifyWhenReplaceable(asset, Move(callback.Value()));
    //
    // 오류: 시작 전·빈 id·빈 callback InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 할당
    // 실패.
    Result<void> NotifyWhenReplaceable(AssetId asset, AssetReplaceableCallback&& callback) noexcept;

    // 11.7절 4의 순서로 한 단계 진행한다. 오류: WrongThread, callback 안 WrongContext, Shutdown 뒤
    // ShuttingDown, 초기화 전 InvalidArgument.
    Result<AssetManagerPumpResult> Pump(const AssetManagerPumpBudget& budget = {}) noexcept;

    // 원천에서 내용이 바뀐 에셋을 새 판으로 바꾼다(AS 22.9절 — 에디터 저장·재임포트). 상주·로드
    // 중인 assets와 그것을 Hard로 가리키는 상주 패키지(전이)를 다음 Pump에서 지난 판으로 만든다.
    // 이미 준 lease·티켓은 놓을 때까지 지난 판을 읽고, 그 뒤의 요청은 새로 준비해 로드한다. 쓰는
    // 쪽은 AssetRevision이 바뀐 것을 보고 새로 요청한 뒤, 준비되면 옛 lease를 놓는다. 상주도 로드
    // 중도 아닌 id는 할 일이 없다(다음 요청이 이미 새 내용이다). 로드·준비 중이면 끝난 다음에
    // 바꾼다. callback·Discard 관찰자 안에서도 부를 수 있다(목록에만 적는다). Discard 관찰자는 지난
    // 판이 될 때 한 번, 그 패키지를 실제로 Discard할 때 한 번 더 불린다.
    //
    // 사용 예(머티리얼을 저장한 뒤):
    //   const AssetId saved[] = {material};
    //   if (auto listed = manager.RefreshAssets(saved); !listed) { Log::Error(...); }
    //   ...
    //   if (manager.AssetRevision(material) != seen) { /* 새로 요청한다 */ }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, Shutdown 뒤 ShuttingDown, 준비자 없음(매니페스트
    // 모드 — 내용이 바뀌지 않는다) Unsupported, null id InvalidArgument, 할당 실패. 실패하면
    // 아무것도 적지 않는다.
    Result<void> RefreshAssets(Span<const AssetId> assets) noexcept;

    // 에셋이 새 판으로 바뀔 수 있는지다(준비자가 있는 AssetManager — 에디터). 거짓이면 내용이
    // 끝까지 그대로라, 사본을 만든 쪽이 에셋을 바로 놓아도 된다. 참이면 AssetRevision이 상주한
    // 에셋만 세므로 바뀐 것을 알려면 사본과 함께 lease를 쥔다. 시작 전에는 거짓이다. 어느
    // 스레드에서든 읽는다.
    //
    // 사용 예(에셋에서 사본을 만든 뒤):
    //   if (manager.CanRefreshAssets()) { entry.lease = Move(lease); }
    bool CanRefreshAssets() const noexcept;

    // asset의 상주 패키지가 지난 판이 된 횟수다(0에서 시작한다 — 모르는 id·시작 전·다른 스레드는
    // 0). 쓰는 쪽이 자기 사본을 만들 때의 값과 비교한다.
    uint32 AssetRevision(AssetId asset) const noexcept;

    // RefreshAssets에 적힌 id 가운데 끝난 것의 수다(0에서 시작해 늘기만 한다 — 상주하지 않아 바꿀
    // 것이 없던 id도 센다). 로드에 실패한 에셋은 상주하지 않아 AssetRevision이 오르지 않으므로,
    // 실패를 다시 시도할 때를 이 값으로 정한다(AssetVersionWatch). 시작 전·다른 스레드는 0이다.
    uint64 CompletedRefreshes() const noexcept;

    // RefreshAssets가 적었지만 아직 끝나지 않은 id 수다(로드·준비 중이거나 진행 중 로드가 쓰는 것 —
    // 진단·시험).
    uint32 PendingRefreshes() const noexcept;

    // 에셋 언어를 정한다(Localization 6.5절 LZ5d3b, UE 현재 언어의 LocalizedPackages). 매니페스트의
    // 언어별 판 짝 테이블과 culture로 해석 테이블을 다시 짓고, 다음 요청부터 원본 AssetId를 그
    // 언어의 판으로 바꾼다 —
    // RequestAsset·LoadBlocking·RunWhenReady·AcquireResidentLease·FindLoadedObject·LoadPrimaryAsset·
    // EstimatePrimaryAsset의 대상과 로드하는 Hard 의존·import(티켓·lease의 Asset()은 판이다).
    // FindByPath·AssetType·lease를 받는 API·AddEntries는 바꾸지 않는다. 처음은 원본(빈 테이블)이고,
    // 원문 언어(en)는 en 계열 지역 판(en-US 등)이 없는 한 원본이고 pseudo 언어는 언제나 원본이다.
    // 이미 상주한 에셋과 진행 중 요청은 그대로다(언어를 바꾸면 레벨을 다시 읽는다 — 옛 판으로 읽은
    // 레벨의 의존을 AcquireResidentLease로 찾으면 NotReady다).
    //
    // 예:
    //   auto culture = CultureTag::Parse("ko-KR");
    //   if (auto set = manager.SetAssetCulture(culture.Value()); !set) { /* 테이블 그대로 */ }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread, callback 안 WrongContext, Shutdown 뒤
    // ShuttingDown, 준비자가 있음(에디터 소스 모드)·AddEntries가 성공한 적이 있음 Unsupported,
    // 테이블에 없는 언어 Unsupported·빈 태그 InvalidArgument, 짝 테이블 위반 CorruptData, 한 원본에
    // 맞는 판 폴더가 너무 많음 CapacityExceeded, 할당 실패(LocalizedAssetRedirects::Build —
    // 실패하면 앞 언어 그대로).
    Result<void> SetAssetCulture(const CultureTag& culture) noexcept;

    // SetAssetCulture(culture)와 같되 typeCultures의 타입은 그 언어의 판을 쓴다(Localization 6.5절
    // LZ11 — UE SetCurrentAssetGroupCulture). 그 언어의 판이 없으면 원본이다. 부를 때마다 테이블
    // 전체를 다시 정하므로 이어 가려는 타입도 다시 넘긴다. 뷰는 호출 동안만 빌린다.
    //
    // 예(글은 한국어, 음성은 영어):
    //   const AssetTypeCulture voices[] = {{TypeIdOf<SoundWave>(), english}};
    //   auto set = manager.SetAssetCulture(korean, Span<const AssetTypeCulture>(voices));
    //
    // 오류(실패하면 앞 테이블 그대로): SetAssetCulture(culture)의 오류(typeCultures의 언어도 같은
    // 검사를 받는다), 같은 타입이 두 번 InvalidArgument.
    Result<void> SetAssetCulture(const CultureTag& culture,
                                 Span<const AssetTypeCulture> typeCultures) noexcept;

    // asset을 지금 에셋 언어로 요청하면 로드할 AssetId다(SetAssetCulture의 해석 테이블 — 판이
    // 있으면 판, 없으면 asset 그대로, 로드하지 않는다). 원본 id와 로드된 객체에서 얻은 판 id를 같은
    // 키로 맞출 때 쓴다(렌더·UI 캐시 — Localization 6.5절 LZ5d3c). 매니페스트에 없는 id도 그대로
    // 돌려준다. 결과는 다음 SetAssetCulture까지 유효하다. 소유 스레드, callback 안에서도 되고
    // Shutdown 뒤에도 마지막 테이블로 답한다.
    //
    // 예:
    //   auto key = manager.ResolveLocalizedAsset(component.texture);
    //   if (key) { cache.Acquire(key.Value()); }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread.
    Result<AssetId> ResolveLocalizedAsset(AssetId asset) const noexcept;

    // asset이 언어별 판이면 그 원본 AssetId, 아니면(원본·판 없는 에셋·매니페스트에 없는 id) asset
    // 그대로다(매니페스트 짝 테이블 전체 — 지금 언어와 무관, 로드하지 않는다). 판 lease의
    // Asset()에서 요청한 원본(논리) id를 얻어 언어와 무관한 키·저장 값으로 쓸 때 쓴다(스크립트 에셋
    // 값 — Localization 6.5절 LZ5d3c). 판 하나는 원본 하나에만 속한다(매니페스트 검증 — LZ5d2a).
    // 소유 스레드, callback 안·Shutdown 뒤에도 된다.
    //
    // 예:
    //   auto source = manager.SourceAssetOf(lease.Asset());
    //   if (source) { slots.Adopt(source.Value(), Move(lease)); }
    //
    // 오류: 시작 전 InvalidArgument, WrongThread.
    Result<AssetId> SourceAssetOf(AssetId asset) const noexcept;

    // 로더 항목 테이블과 AssetManager 테이블을 한 묶음으로 바꾼다(AS 22.4절 1 — 에디터 소스
    // 준비자가 쿠킹한 항목을 넘긴다). add는 덧붙이거나 같은 id 칸을 덮고(같은 항목이면 무동작),
    // remove는 칸을 빈 칸으로 만든다. 칸 번호는 바뀌지 않는다. 예:
    //   if (auto added = manager.AddEntries(cooked.View(), {}, &diagnostic); !added) { ... }
    // 오류: 시작 전 InvalidArgument, WrongThread, callback 안 WrongContext, Shutdown 뒤
    // ShuttingDown, 언어별 판 해석 테이블이 비어 있지 않음(SetAssetCulture — 판 짝이 매니페스트
    // 항목에 묶여 있다) Unsupported, 그 밖은 AssetLoader::PrepareAddEntries와 같다(실패하면 두
    // 테이블 모두 그대로).
    Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                            AssetDiagnostic* failure = nullptr) noexcept;

    // 상태 테이블을 채운다. 오류: WrongThread, 할당 실패.
    Result<void> Describe(AssetManagerSnapshot& out) const noexcept;

    // 11.7절 12. 두 번째 호출은 무동작. 오류: WrongThread, callback 안 WrongContext.
    Result<void> Shutdown() noexcept;

    struct Impl;

private:
    friend class AssetLease;
    friend class LoadTicket;
    friend class PrimaryAssetTicket;
    friend class DeferredCommand;
    friend class AssetScope;

    Result<ObjectAccessContext> BeginWith(const AssetLease& lease) const noexcept;

    AssetManagerConfig config_;
    Impl* impl_ = nullptr;
};

} // namespace rocks

// AssetLease는 lane 전달 가능하다(11.7절 14 — 받는 lane은 이동·소멸만, 소멸은 해제 큐로 다음 Pump가
// 반영한다).
ROCKS_LANE_TRANSFERABLE(rocks::AssetLease);

// World 바깥 조회 창의 계약 키 SubsystemKeyOf<AssetManager>()다(Docs/Design/EngineRuntime 33장 —
// EngineAssets 없는 편집 World의 ComponentAssetLoader가 에디터 셸 viewport AssetManager를 찾는다).
// 넣는 모듈과 찾는 모듈의 키가 같도록 export한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AssetManager, ROCKS_ASSETRUNTIME_API)
