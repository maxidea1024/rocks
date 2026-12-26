#pragma once

#include "StreamedBulkSystem.h"

#include <AssetRuntime/AssetEntrySink.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>

// AssetManager의 내부 상태다(Docs/Design/AssetSystem 11.7절). 정의는 기능별 파일에 나뉜다:
// AssetManager.cpp(공개 API·handle 클래스), AssetManagerHandles.cpp(슬롯·해제
// 큐·티켓·callback·scope· 보류 명령), AssetManagerUnits.cpp(상주 단위·간선
// 표·병합·Closing·Discarding).
namespace rocks {

constexpr uint32 ManagerNoIndex = NumericLimits<uint32>::Max();
// handle 슬롯 블록 하나의 슬롯 수와 블록 표 크기다(11.7절 6 — 블록은 옮기지 않고 표는 고정 크기라
// 다른 스레드의 소멸자가 Game 스레드의 확장과 경쟁하지 않는다). 최대 handle 수 = 둘의 곱
// (AssetManagerMaxLiveHandles).
constexpr uint32 ManagerSlotsPerBlock = 256;
constexpr uint32 ManagerMaxSlotBlocks = AssetManagerMaxLiveHandles / ManagerSlotsPerBlock;
static_assert(ManagerMaxSlotBlocks * ManagerSlotsPerBlock == AssetManagerMaxLiveHandles,
              "AssetManagerMaxLiveHandles must be a whole number of slot blocks");

enum class ManagerSlotKind : uint8 {
    Free,
    Ticket,
    Lease,
    Deferred,
    PrimaryTicket
};

// 공개 handle 객체(LoadTicket·AssetLease·DeferredCommand) 하나의 슬롯이다. 주소가 고정이다.
// objectAlive·record·payload는 Game 스레드가 발급 때 쓰고, 다른 스레드는 소멸 때 nextReleased만
// 큐 뮤텍스 아래에서 쓴다(그 슬롯은 객체가 살아 있는 동안 재사용되지 않는다).
struct ManagerSlot {
    ManagerSlot* nextReleased = nullptr;
    // 이 슬롯의 번호다(블록을 만들 때 정한다).
    uint32 self = 0;
    uint32 generation = 1;
    uint32 nextFree = ManagerNoIndex;
    ManagerSlotKind kind = ManagerSlotKind::Free;
    // 객체가 살아 있는지(소멸이 큐를 거쳐 Pump가 처리하면 false)다.
    bool objectAlive = false;
    // scope Revoke·Shutdown이 보유를 이미 거두었는지다(소멸은 보유를 다시 줄이지 않는다).
    bool revoked = false;
    // 티켓·보류 명령 기록 번호(Ticket·Deferred)다.
    uint32 record = ManagerNoIndex;
    // lease의 보유 대상 패키지 기록 번호와 scope다(Lease).
    uint32 package = ManagerNoIndex;
    uint32 scope = ManagerNoIndex;
    AssetId asset{};
    ObjectHandle assetObject{};
    ObjectHandle packageHandle{};
};

struct ManagerSlotBlock {
    ManagerSlot slots[ManagerSlotsPerBlock];
};

// 티켓 기록이다(Game 스레드만). 공개 LoadTicket의 것(slot 있음)과 LoadBlocking·보류 명령의 내부
// 티켓(slot 없음)이 같은 표를 쓴다.
struct ManagerTicket {
    bool used = false;
    uint32 nextFree = ManagerNoIndex;
    uint32 slot = ManagerNoIndex;
    uint32 entry = ManagerNoIndex;
    AssetId asset{};
    TypeId expectedType{};
    uint32 scope = ManagerNoIndex;
    AssetLoadHandle loaderHandle{};
    bool loaderHeld = false;
    bool done = false;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    // 보유를 건 패키지 기록 번호다(성공해 관심을 쥔 동안 — 없으면 NoIndex).
    uint32 heldPackage = ManagerNoIndex;
    // 보류 명령의 내부 티켓이면 보유를 단위의 deferred 칸에 건다(아니면 tickets 칸 — 11.7절 3·11).
    bool deferredHold = false;
    // 공개 티켓 객체가 소멸했는지다(callback 전달이 남아 있으면 기록은 그 뒤에 지운다).
    bool released = false;
    // 준비 중이면 준비 handle을 쥔다(AS 22.4절 2 — Ready면 놓고 로더에 요청한다). 요청의
    // 우선순위·취소 토큰을 그때 쓴다.
    bool preparing = false;
    AssetPrepareHandle prepareHandle{};
    LoadPriority priority = LoadPriority::Normal;
    CancelToken cancel;
    AssetReadyCallback callback;
    bool callbackRegistered = false;
    bool callbackDelivered = false;
    // 시작한 순서다(RefreshAssets가 그 전에 시작한 준비를 가린다 — AS 22.9절).
    uint64 serial = 0;
};

// 보류 명령 기록이다(11.7절 9).
struct ManagerDeferred {
    bool used = false;
    uint32 nextFree = ManagerNoIndex;
    uint32 slot = ManagerNoIndex;
    uint32 ticket = ManagerNoIndex;
    uint32 scope = ManagerNoIndex;
    DeferredRun run;
    DeferredFail fail;
    // 끝을 앞당긴 원인(Cancelled·ScopeClosed·ShuttingDown — 없으면 None)이다.
    ErrorCode stop = ErrorCode::None;
    bool done = false;
};

// PrimaryAsset 묶음 티켓 기록이다(11.7절 10). 구성 요청마다 내부 티켓을 쥔다(대표가 먼저, 그다음
// 구성원 AssetId 순).
struct ManagerPrimary {
    explicit ManagerPrimary(Allocator& allocator) noexcept : tickets(allocator) {
    }

    bool used = false;
    uint32 nextFree = ManagerNoIndex;
    uint32 slot = ManagerNoIndex;
    uint32 scope = ManagerNoIndex;
    Array<uint32> tickets;
    PrimaryReadyCallback callback;
    bool callbackRegistered = false;
    bool callbackDelivered = false;
    bool released = false;
    // 끝을 앞당긴 원인(Cancelled·ScopeClosed·ShuttingDown — 없으면 None)이다.
    ErrorCode stop = ErrorCode::None;
};

struct ManagerScope {
    bool used = false;
    bool revoked = false;
    uint32 generation = 1;
    uint32 nextFree = ManagerNoIndex;
};

// 상주 패키지 기록이다(11.7절 3). 단위가 끝날 때까지 남는다(티켓·lease는 이 번호로 보유를 걸어
// 단위 병합과 무관하다).
struct ManagerPackage {
    bool used = false;
    uint32 nextFree = ManagerNoIndex;
    uint32 entry = ManagerNoIndex;
    AssetId asset{};
    ObjectHandle handle{};
    ObjectHandle assetObject{};
    uint32 loaderSlot = ManagerNoIndex;
    uint32 unit = ManagerNoIndex;
    // 같은 단위의 다음 패키지(침입 연결 — 병합이 할당 없이 이어 붙인다)다.
    uint32 nextInUnit = ManagerNoIndex;
    bool discarded = false;
    // 지난 판이다(RefreshAssets — entryPackage·로더 공개에서 빠졌고 보유가 끝나면 Discard된다).
    bool superseded = false;
    // 지난 판 집합을 모으는 표지(모을 때마다 다른 값)다.
    uint64 refreshStamp = 0;
};

// 지난 판 패키지의 sidecar 이름과 쿠킹 키다. 로더 항목은 새 판으로 바뀌므로 지난 판이 될 때 옮겨
// 둔다.
struct ManagerSupersededFiles {
    ContentHash sidecarHash{};
    ContentHash optionalSidecarHash{};
    ContentHash cookKey{};
};

// RefreshAssets가 적은 id 하나다(AS 22.9절).
struct ManagerRefresh {
    AssetId asset{};
    // 이 값 이하의 티켓은 바꾸기 전에 시작했다 — 그 준비가 끝날 때까지 id를 지켜본다(옛 내용을 쿠킹
    // 중일 수 있다).
    uint64 serial = 0;
    // 그때 상주하던 판은 이미 바꿨고(없었거나), 먼저 시작한 준비만 기다린다.
    bool applied = false;
    // 이번 적용에서 끝나 목록에서 뺀다.
    bool done = false;
};

// 상주 단위다(11.7절 3). 구성 패키지는 침입 연결 목록이고, 병합하면 목록을 한 단위로 이어 붙이고
// 다른 단위는 지운다(할당 없음).
struct ManagerUnit {
    bool used = false;
    uint32 nextFree = ManagerNoIndex;
    ResidentUnitState state = ResidentUnitState::Resident;
    uint32 firstPackage = ManagerNoIndex;
    uint32 lastPackage = ManagerNoIndex;
    uint32 packageCount = 0;
    uint64 tickets = 0;
    uint64 leases = 0;
    uint64 deferred = 0;
    int64 inbound = 0;
    // Discarding 단위에서 다음에 Discard할 패키지다.
    uint32 discardNext = ManagerNoIndex;
    // 도달 탐색 표지(탐색마다 다른 값)다.
    uint64 visitStamp = 0;
    uint64 backStamp = 0;
};

// (소유 패키지, 대상 패키지) 간선 쌍이다.
struct ManagerEdgeKey {
    ObjectHandle owner{};
    ObjectHandle target{};

    bool operator==(const ManagerEdgeKey&) const noexcept = default;
};

template <>
struct Hash<ManagerEdgeKey> {
    uint64 operator()(const ManagerEdgeKey& key) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(key.owner), Hash<ObjectHandle>{}(key.target));
    }
};

// 패키지 하나의 간선 이웃(다중도가 양수인 쌍)이다. 상주가 아닌 패키지(PostLoading 등)도 갖는다.
struct ManagerEdgeNode {
    explicit ManagerEdgeNode(Allocator& allocator) noexcept : in(allocator), out(allocator) {
    }

    Array<ObjectHandle> in;
    Array<ObjectHandle> out;
};

// 해제 큐다(11.7절 6 — 뮤텍스 + 침입 연결, 할당 없음).
struct ManagerReleaseQueue {
    platform::Mutex mutex;
    ManagerSlot* head = nullptr;
};

// Discard 통지 관찰자 칸이다(11.7절 15).
struct ManagerDiscardObserver {
    AssetDiscardObserver observer = nullptr;
    void* user = nullptr;
    uint64 id = 0;
};

// NotifyWhenReplaceable로 기다리는 칸이다.
struct ManagerReplaceableWait {
    AssetId asset;
    AssetReplaceableCallback callback;
    uint32 pumps = 0;
    // 이번 Pump에서 부른다(DeliverReplaceable 안에서만 쓴다).
    bool ready = false;
    // 오래 기다린다는 Warning을 냈다.
    bool warned = false;
};

// AssetManager 로그 분류다.
inline constexpr LogCategory LogAssetManager{"AssetManager"};

// 준비자에게는 자신이 항목 표 창(AssetEntrySink)이다(AS 22.4절 2 — 공개 AddEntries와 같은 순서의
// 내부 경로라 준비자 Pump의 콜백 표시 중에도 된다).
struct AssetManager::Impl final : public AssetEntrySink {
    Impl(AssetManager& owner, const AssetManagerConfig& config) noexcept;
    ~Impl();

    AssetManager& owner;
    const AssetManagerConfig& config;
    Allocator& allocator;
    UniquePtr<ReferenceObserver> observer;
    UniquePtr<ObjectRegistry> registry;
    AssetLoaderConfig loaderConfig;
    // 언어별 에셋 판 해석 표다(Localization 6.5절 LZ5d3b — 로더가 빌린다, 로더보다 먼저 만들고
    // 늦게 놓는다).
    LocalizedAssetRedirects redirects;
    // 매니페스트 판 짝 테이블의 (원본, 판) 행을 판 GuidLess 순으로 둔 것이다(SourceAssetOf —
    // Initialize가 짓는다).
    Array<LocalizedAssetRedirect> variantSources;
    // AddEntries가 한 번이라도 성공했는지다(그 뒤 SetAssetCulture는 Unsupported — 판 짝 테이블은
    // 처음 매니페스트의 항목에 묶여 있다).
    bool entriesChanged = false;
    UniquePtr<AssetLoader> loader;
    // 스트리밍 bulk 범위 읽기다(AS 20.6 — config.streamedIo가 있을 때만).
    UniquePtr<detail::StreamedBulkSystem> streamed;
    ObjectAccessContext access{};
    uint64 ownerThread = 0;
    bool shutDown = false;
    // callback·보류 명령·준비자 Pump 실행 중인지다(Pump·LoadBlocking·Shutdown·AddEntries는
    // WrongContext — 11.7절 5, AS 22.4절 2).
    bool inCallback = false;
    // 패키지 준비자(config.preparer — 없으면 매니페스트 모드)와 LoadBlocking 준비 대기 계수다.
    AssetPackagePreparer* preparer = nullptr;
    // 준비자 Pump 실행 중인지다(sink는 이 안에서만 쓴다 — 밖이면 platform::Fatal).
    bool inPreparerPump = false;
    uint64 prepareWaits = 0;
    uint64 prepareWaitNanoseconds = 0;

    // Discard 통지 관찰자(등록 순서)와 다음 id다(11.7절 15).
    ManagerDiscardObserver discardObservers[MaxAssetDiscardObservers] = {};
    uint32 discardObserverCount = 0;
    uint64 nextDiscardObserver = 1;
    // 이번 Pump에 Discard를 시작한 단위의 구성 AssetId와 단위마다 끝 자리다(ProcessClosing이 모으고
    // NotifyDiscards가 부른다 — 단위 표를 도는 중에 관찰자를 부르지 않는다). 용량은 Pump가 잡는다.
    Array<AssetId> discardedAssets;
    Array<uint32> discardedUnitEnds;

    // 등록 순서다.
    Array<ManagerReplaceableWait> replaceableWaits;

    // handle 슬롯(고정 블록)과 빈 칸 목록, 살아 있는 handle 객체 수(다른 스레드가 줄인다)다.
    ManagerSlotBlock* blocks[ManagerMaxSlotBlocks] = {};
    uint32 blockCount = 0;
    uint32 freeSlot = ManagerNoIndex;
    uint32 liveObjects = 0;
    ManagerReleaseQueue releases;

    Array<ManagerTicket> tickets;
    uint32 freeTicket = ManagerNoIndex;
    Array<ManagerDeferred> deferred;
    uint32 freeDeferred = ManagerNoIndex;
    uint32 activeDeferred = 0;
    Array<ManagerScope> scopes;
    uint32 freeScope = ManagerNoIndex;
    Array<ManagerPrimary> primaries;
    uint32 freePrimary = ManagerNoIndex;

    Array<ManagerPackage> packages;
    uint32 freePackage = ManagerNoIndex;
    // 매니페스트 항목마다 지금 상주(Resident·Closing)인 패키지 기록 번호다(Discarding이면 없음).
    Array<uint32> entryPackage;
    HashMap<ObjectHandle, uint32> packageOf;
    Array<ManagerUnit> units;
    uint32 freeUnit = ManagerNoIndex;
    uint64 stamp = 0;
    uint32 createdUnits = 0;
    // 이번 Pump의 ProcessClosing이 RootRef를 놓은 패키지 수다(AssetManagerPumpResult).
    uint32 releasedPackages = 0;

    HashMap<ManagerEdgeKey, int64> edges;
    HashMap<ObjectHandle, uint32> edgeNodeOf;
    Array<ManagerEdgeNode> edgeNodes;
    Array<uint32> freeEdgeNodes;
    // 이번 묶음에서 간선이 빠져 빌 수 있는 이웃 칸이다(묶음 끝에 비었으면 해제한다 — 같은 묶음의
    // 뒤 간선이 그 칸에 다시 이을 수 있다).
    Array<ObjectHandle> emptiedEdgeNodes;
    uint64 lateEdgesIntoDiscarding = 0;
    bool lateEdgeWarned = false;

    // Pump 작업 공간이다. published·changes는 처리하지 못한 것(할당 실패)을 다음 Pump까지 쥔다.
    Array<AssetLoaderPublished> published;
    Array<ReferenceEdgeDelta> changes;
    Array<uint32> workStack;
    Array<uint32> mergeSet;
    Array<uint32> cycleOwners;
    Array<uint32> cycleTargets;

    // 새 판으로 바꾸기다(AS 22.9절). refreshSet은 집합 하나의 작업 공간이다.
    Array<ManagerRefresh> refreshes;
    uint64 completedRefreshes = 0;
    HashMap<AssetId, uint32, SeededHash<AssetId>> revisions;
    HashMap<uint32, ManagerSupersededFiles> supersededFiles;
    Array<uint32> refreshSet;
    Array<const CookedManifestEntry*> supersededEntries;
    uint64 ticketSerial = 0;
    Array<AssetId> scratchAssets;
    Array<uint32> scratchSlots;
    Array<uint32> deliver;

    bool OnOwnerThread() const noexcept;
    // 로더 항목 표와 entryPackage의 칸 수가 같다(항목은 AddEntries로만 바꾼다 — AS 22.4절 1).
    // 다르면 누가 Loader()로 직접 바꾼 계약 위반이라 platform::Fatal이다(경계 밖 접근 전에).
    void RequireEntryTableInSync() const noexcept;
    ManagerSlot& Slot(uint32 index) noexcept;
    const ManagerSlot& Slot(uint32 index) const noexcept;
    bool ValidSlot(uint32 index, uint32 generation, ManagerSlotKind kind) const noexcept;

    // ---- handle 슬롯·해제 큐(AssetManagerHandles.cpp) ----
    Result<uint32> TakeSlot(ManagerSlotKind kind) noexcept;
    void FreeSlot(uint32 index) noexcept;
    void PostRelease(uint32 index) noexcept;
    void DrainReleases() noexcept;

    Result<uint32> TakeTicket() noexcept;
    void FreeTicket(uint32 index) noexcept;
    // deferredHold면 보류 명령의 내부 티켓이다(보유를 deferred 칸에 건다).
    Result<uint32> StartTicket(const AssetRequest& request, AssetDiagnostic* failure,
                               bool deferredHold = false) noexcept;
    void CompleteTicket(uint32 index) noexcept;
    void FinishTicketResult(uint32 index, AssetLoadStatus status) noexcept;
    void ReleaseTicketHold(uint32 index) noexcept;
    void EndTicket(uint32 index, ErrorCode error) noexcept;
    void CompleteTickets() noexcept;
    Result<AssetLease> MakeLease(uint32 package, uint32 scope) noexcept;
    uint32 DeliverCallbacks() noexcept;
    uint32 RunDeferred() noexcept;
    void FreeDeferred(uint32 index) noexcept;
    void RevokeScope(uint32 scope, ErrorCode reason) noexcept;

    // ---- PrimaryAsset·bundle(AssetManagerPrimary.cpp) ----
    Result<void> ResolvePrimary(AssetId asset, Span<const StringView> bundles, Array<AssetId>& out,
                                AssetDiagnostic* failure) const noexcept;
    Result<uint32> TakePrimary() noexcept;
    void FreePrimary(uint32 index) noexcept;
    void EndPrimary(uint32 index, ErrorCode reason) noexcept;
    void ReleasePrimary(uint32 index) noexcept;
    Result<PrimaryAssetLease> TakePrimaryResult(uint32 index,
                                                AssetDiagnostic& diagnostic) noexcept;
    uint32 DeliverPrimary() noexcept;
    bool ScopeOpen(uint32 scope) const noexcept;

    // ---- 상주 단위(AssetManagerUnits.cpp) ----
    Result<void> IngestPublished() noexcept;
    Result<uint32> TakeUnit() noexcept;
    void FreeUnit(uint32 index) noexcept;
    uint32 UnitOf(ObjectHandle package) const noexcept;
    void AddHold(uint32 package, uint64 ManagerUnit::* counter) noexcept;
    void DropHold(uint32 package, uint64 ManagerUnit::* counter) noexcept;
    Result<void> ApplyEdgeChanges() noexcept;
    void CoalesceChanges() noexcept;
    void LinkEdge(ObjectHandle owner, ObjectHandle target) noexcept;
    void UnlinkEdge(ObjectHandle owner, ObjectHandle target) noexcept;
    // 묶음에서 빈 이웃 칸을 해제한다(ApplyEdgeChanges 끝).
    void ReleaseEmptiedEdgeNodes() noexcept;
    int64 InboundOf(uint32 unit) const noexcept;
    void CheckCycle(uint32 from, uint32 to) noexcept;
    void MergeUnits() noexcept;
    uint64 LoaderHolds(uint32 unit) const noexcept;
    void JudgeClosing() noexcept;
    uint32 ProcessClosing(uint32 maxDiscards) noexcept;
    // ProcessClosing이 모은 단위마다 Discard 관찰자를 부른다(11.7절 15).
    void NotifyDiscards() noexcept;
    void EndUnit(uint32 unit) noexcept;

    // ---- 새 판으로 바꾸기(AssetManagerRefresh.cpp — AS 22.9절) ----
    // 적어 둔 id를 진행하고 이번에 지난 판이 된 패키지 수를 준다. 할당이 실패하면 남은 것은 다음
    // Pump에서 한다. discardedAssets·discardedUnitEnds 용량은 Pump가 잡았다.
    uint32 ApplyRefreshes() noexcept;
    // serial 이하의 티켓이 아직 준비 중인가다.
    bool HasPreparingTicket(uint64 serial) const noexcept;
    // 로더가 공개했지만 아직 넘겨받지 않은 패키지인가다(PostLoad 중이거나 넘겨받기가 미뤄졌다).
    bool AwaitsIngest(ObjectHandle package) const noexcept;
    // root와 그것을 Hard로 가리키는 상주 패키지를 refreshSet에 모은다. 진행 중인 로드가 쓰는
    // 패키지나 아직 넘겨받지 않은 소유자가 있으면 거짓이다.
    bool CollectRefreshSet(uint32 root) noexcept;
    // refreshSet을 지난 판으로 만든다. 할당 실패면 아무것도 바꾸지 않는다.
    Result<void> SupersedeSet() noexcept;
    // refreshSet에 든 목록의 id를 모두 바꾼 것으로 적는다.
    void MarkRefreshesApplied() noexcept;

    // ---- 준비·항목 표 바꾸기(AssetManagerPrepare.cpp — AS 22.4절 1·2) ----
    // 시계(로더 설정의 시계, 없으면 단조 시계)다.
    uint64 Now() const noexcept;
    // 준비자가 있고 asset이 로더 표에서 상주·Held가 아니면 준비한다.
    bool NeedsPrepare(AssetId asset) const noexcept;
    // 상주(Closing 포함)하지도, 공개·진행 중 단위에 있지도 않은지다.
    bool IsReplaceable(AssetId asset) const noexcept;
    // 지금 요청하면 새로 준비하는지다. 준비 중인 같은 에셋 티켓이 있으면 그 준비에 붙으므로
    // 거짓이다.
    bool IsFreshOnRequest(AssetId asset) const noexcept;
    // asset을 기다리는 NotifyWhenReplaceable이 남았는지다.
    bool IsReplacementPending(AssetId asset) const noexcept;
    // 오래 기다린 칸을 알린다(같은 에셋은 한 번만).
    void WarnLongWait(ManagerReplaceableWait& wait) noexcept;
    uint32 DeliverReplaceable() noexcept;
    // 티켓 index의 로더 요청을 낸다(준비 뒤 또는 준비 없이). 실패하면 그 오류이고 티켓은 그대로다.
    Result<void> RequestFromLoader(uint32 index, AssetDiagnostic* failure) noexcept;
    // 준비자 Pump를 콜백 표시 안에서 부른다.
    Result<void> PumpPreparer(AssetPrepareWork work) noexcept;
    // Preparing 티켓 하나·모두를 진행한다(취소 → Ready면 로더 요청 → Failed면 끝).
    void AdvancePreparing(uint32 index) noexcept;
    void AdvancePreparingTickets() noexcept;
    // LoadBlocking의 준비 대기다(CookAndDeliver → 진행 → 넘기기 미룸이면 로더 완료를 거둔다).
    // 끝나면 티켓은 로더 요청을 쥐었거나 끝났다. 한 바퀴에서 로더 완료가 0인데 준비가 그대로면
    // platform::Fatal이다(준비자 계약 위반).
    void WaitForPrepared(uint32 index) noexcept;
    // 티켓이 끝날 때까지 준비와 로더를 차례로 기다린다(LoadBlocking·LoadPrimaryBlocking).
    void WaitForTicket(uint32 index, const char* site) noexcept;
    // 공개 AddEntries와 sink AddEntries의 본체다(문맥 확인 뒤).
    Result<void> ChangeEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                               AssetDiagnostic* failure) noexcept;

    // sink 호출이 준비자 Pump 안(소유 스레드)인지 본다. 밖이면 계약 위반이라 platform::Fatal이다.
    void RequireInPreparerPump() const noexcept;

    // ---- AssetEntrySink(준비자 Pump 안) ----
    Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                            AssetDiagnostic* failure) noexcept override;
    AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept override;
    const CookedManifestEntry* FindEntry(AssetId asset) const noexcept override;
    AssetId FindEntryByPathKey(StringView path) const noexcept override;
};

} // namespace rocks
