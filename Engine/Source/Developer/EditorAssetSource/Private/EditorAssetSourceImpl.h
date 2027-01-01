#pragma once

#include "EditedCopyFileSystem.h"
#include "EditorAssetSourceInternal.h"
#include "EditorDerivedRecipes.h"
#include "EditorPrepareWorker.h"

#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <EditorAssetSource/EditorSourceTypeUpdater.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>

// 소스 상태와 준비 테이블이다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부").
namespace rocks {

// 준비 기록의 상태다.
enum class EditorPrepareRecordState : uint8 {
    // 쿠킹을 기다린다(Begin이 붙을 수 있다).
    Pending,
    // 쿠킹이 끝났다(결과 항목 — 넘기기 전이면 handle은 Pending).
    Cooked,
    // 기록이 실패했다(기록 error·diagnostic — 비어 있으면 handle마다 실패가 있다).
    Failed
};

// 준비 기록 하나다(기록 테이블 칸). handle만 칸 번호를 가리키고, 붙은 handle이 0이 되면 버린다.
struct EditorPrepareRecord {
    explicit EditorPrepareRecord(Allocator& allocator) noexcept
        : closure(allocator), entries(allocator) {
    }

    bool live = false;
    // 처음 Begin의 에셋이다.
    AssetId root{};
    // Begin 때 폐포(셸 색인의 Hard·bundle 구성원, id 오름차순)다.
    Array<AssetId> closure;
    // 붙은 handle의 우선순위 최댓값과 Begin 순번이다(Tick이 고르는 순서).
    LoadPriority priority = LoadPriority::Low;
    uint64 sequence = 0;
    // Cooked가 된 차례다(넘기기 순서 — AS5d3 "쿠킹 순번").
    uint64 cookSequence = 0;
    EditorPrepareRecordState state = EditorPrepareRecordState::Pending;
    // 쿠킹 결과 항목이다(폐포 전체, id 오름차순 — AS5d2b가 채운다).
    Array<CookedManifestEntry> entries;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic{};
    usize handles = 0;
    // 일 칸에 넘겼다(거둘 때 내린다 — Begin·고르기가 건너뛴다, 22.4.2 9).
    bool cooking = false;
    // 일에 있는 동안 마지막 handle이 놓였다(거둘 때 결과를 버리고 칸을 놓는다 — Describe가 세지
    // 않는다).
    bool abandoned = false;
};

// 준비 일 하나다(Docs/Design/AssetSystem 22.4.2 9 — AS5f3a). Game이 채워 넘기고(넘기기), 준비 쪽이
// 쿠킹 2–5·OnPrepared·CloseOpened를 해 결과 칸만 쓰고(일), Game이 기록에 옮긴다(거두기). 소스에
// 하나다(한 번에 일 하나).
struct EditorPrepareJob {
    explicit EditorPrepareJob(Allocator& allocator) noexcept
        : rootIds(allocator), listeners(allocator), entries(allocator), prepared(allocator),
          targetIds(allocator) {
    }

    // 넘겼고 아직 거두지 않았다(Game 상태).
    bool active = false;
    // 넘기는 값: 기록 번호·뿌리, 쿠킹 1단계가 모은 뿌리 id, listener 목록 복사(용량은
    // AddListener가 잡는다), 취소 마커, 시작 시각(설정 시계), 타입 테이블 지문.
    uint32 record = 0;
    AssetId root{};
    Array<AssetId> rootIds;
    Array<EditorAssetSourceListener*> listeners;
    platform::Atomic<bool> cancel{false};
    uint64 started = 0;
    // 타입 테이블 지문이다(Game이 넘길 때 구한다 — TypeRegistry 전체 목록은 소유 스레드
    // 전용, 22.4.2 2).
    ContentHash typeTable{};
    // 돌려받는 값: 기록 결과(Cooked·Failed와 그 error·diagnostic, 결과 항목 — id 오름차순), 수,
    // 끝난 시각·listener 시간, 닫기 오류(None이면 없음).
    EditorPrepareRecordState state = EditorPrepareRecordState::Pending;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic{};
    Array<CookedManifestEntry> entries;
    usize targets = 0;
    uint64 cooked = 0;
    uint64 reused = 0;
    uint64 finished = 0;
    uint64 listenerNanoseconds = 0;
    ErrorCode closeError = ErrorCode::None;
    // OnPrepared packages 포인터 배열이다(결과가 Cooked가 되기 전에 용량을 잡는다 — 22.4.1).
    Array<const CookedManifestEntry*> prepared;
    // 대상 id 목록이다(Thread만 — 거두기가 스냅숏 해시를 셸 색인에 돌려준다, 22.4.2 9 AS5f3c).
    Array<AssetId> targetIds;
};

// handle 테이블 칸이다(소스에 하나 — 기록이 여러 client의 handle을 가진다).
struct EditorPrepareHandleSlot {
    // 칸을 쓸 때마다 1씩 오른다(1부터, 넘치면 0을 건너뛴다).
    uint32 generation = 0;
    bool live = false;
    const EditorAssetSourceClient* client = nullptr;
    uint32 record = 0;
    AssetId asset{};
    LoadPriority priority = LoadPriority::Low;
    // handle만의 실패다(쿠킹 1단계·넘기기 — 없으면 None).
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic{};
    // 넘기기가 이 handle을 끝냈다(새 항목 올림·같은 항목·Held라 지금 항목으로 진행 — Ready, AS5d3).
    bool ready = false;
};

// listener 테이블 칸이다(AS5e1 — listener가 null이면 빈 칸).
struct EditorListenerSlot {
    // 칸을 쓸 때마다 오른다(NextEditorSlotGeneration).
    uint32 generation = 0;
    EditorAssetSourceListener* listener = nullptr;
};

// 소스 상태다(Initialize가 만들고 소스가 파괴할 때 놓는다). 멤버 순서가 파괴 순서를 정한다(선언의
// 역순): 준비 스레드가 가장 먼저 멈추고(Thread — 그 스레드가 패키지 집합을 파괴한다), client·패키지
// 집합이 스냅숏·루트 잠금보다 먼저 파괴된다.
struct EditorAssetSource::Impl {
    explicit Impl(Allocator& owner) noexcept
        : allocator(owner), profile(owner), settings(owner), header(owner), record(owner),
          root(owner), verified(owner), classDefaults(owner), judge(owner), handles(owner),
          freeHandles(owner), records(owner), freeRecords(owner), job(owner), listeners(owner),
          listenerOrder(owner), derived(*this), editedCopies(owner), clients(owner) {
    }

    Allocator& allocator;
    EditorAssetSourceConfig config;
    uint64 ownerThread = 0;
    TargetProfile profile;
    CookSettings settings;
    CookedManifest header;
    // 재사용 후보 기록이다(헤더 칸은 소스 헤더와 같다).
    CookedManifest record;
    String root;
    // 기록 항목마다 이번 세션에 확인했는지다(비면 모두 아님 — AS5d2b가 채운다).
    Array<uint8> verified;
    CookClassDefaultsTable classDefaults;
    // 타입이 바뀌어 classDefaults를 다시 만들어야 하는지다(다시 만들기가 실패하면 남는다).
    bool classDefaultsStale = false;
    // PrimaryAsset 판정기다(소스 설정 — 폐포·PrimaryInfo).
    CookPrimaryAssetJudge judge;
    // handle 테이블·빈 칸 목록(용량은 칸 수만큼 미리 잡는다 — Release는 할당하지 않는다)이다.
    Array<EditorPrepareHandleSlot> handles;
    Array<uint32> freeHandles;
    // 기록 테이블·빈 칸 목록이다.
    Array<EditorPrepareRecord> records;
    Array<uint32> freeRecords;
    uint64 nextSequence = 0;
    uint64 nextCookSequence = 0;
    // 소스 고장 상태의 오류다(None이면 정상 — AS5d2b).
    ErrorCode broken = ErrorCode::None;
    // 준비 일 칸이다(AS5f3a).
    EditorPrepareJob job;
    // 누계와 마지막 준비다(Describe).
    EditorAssetSourceStats totals;
    // listener 칸과 부르는 순서(더한 순서의 칸 번호)다(AS5e1).
    Array<EditorListenerSlot> listeners;
    Array<uint32> listenerOrder;
    // 저장하지 않은 파생 에셋 레시피다(AssetSystem 24.7절 — client들이 함께 쓴다).
    EditorDerivedRecipes derived;
    // 성공한 CreateClient가 한 번이라도 있었는지다(그 뒤 AddListener 거부).
    bool clientCreated = false;
    // listener를 부르는 중인지다(재진입 — 중첩 없음).
    bool inListener = false;
    CookRootLock cookLock;
    // 편집본 목록(Game — 다음 넘기기가 쓴다)과, 마지막으로 스냅숏을 만든 뒤 바뀌었는지다(22.10절).
    Array<EditedCopy> editedCopies;
    bool editedCopiesChanged = false;
    // 쿠킹 쪽 파일 시스템이다(Thread만 — config.files가 이것을 가리킨다. 돌리기 테이블은 마지막으로
    // 넘긴 일의 것이고 준비 스레드가 쉴 때만 바꾼다).
    UniquePtr<EditedCopyFileSystem> editedFiles;
    // 스냅숏을 복사할 때의 셸 색인 revision이다. 편집본을 덮으면 스냅숏 revision이 올라 직접 비교할
    // 수 없다.
    uint64 snapshotSource = 0;
    // 그때 셸 색인의 파생 항목 revision이다(AssetSystem 24.7절).
    uint64 snapshotDerived = 0;
    // 소스 색인 스냅숏이다(Thread만 — 셸 색인과 같은 layout, 일을 넘기기 직전에 갱신한다, 22.4.2
    // 4).
    UniquePtr<AssetIndex> snapshot;
    // 쿠킹 쪽 색인이다(Thread면 스냅숏, Inline이면 셸 색인 — 쿠킹 2–5·소스 패키지 집합·OnPrepared
    // 요청). Begin 폐포·쿠킹 1단계·조회는 늘 셸 색인(config.index)이다.
    AssetIndex* cookIndex = nullptr;
    UniquePtr<EditorPackageSet> packages;
    Array<UniquePtr<EditorAssetSourceClient>> clients;
    // 준비 스레드다(Thread만 — 마지막 멤버라 가장 먼저 멈춘다).
    EditorPrepareWorker worker;
};

namespace detail {

// 지금 스레드가 소스 소유 스레드인지다.
bool OnEditorSourceThread(const EditorAssetSource::Impl& impl) noexcept;

// 소유 스레드가 아니면 platform::Fatal이다(값을 돌려주지 않는 함수·접근자).
void RequireEditorSourceThread(const EditorAssetSource::Impl& impl) noexcept;

// listener 호출 중이면 platform::Fatal이다(값을 돌려주지 않는 상태 변경 — 22.4.1 재진입).
void RequireOutsideEditorListener(const EditorAssetSource::Impl& impl) noexcept;

// 설정 시계의 지금 ns다(null이면 platform::MonotonicNanoseconds — Thread면 두 스레드가 부른다).
inline uint64 EditorSourceNow(const EditorAssetSource::Impl& impl) noexcept {
    return impl.config.clock != nullptr ? impl.config.clock(impl.config.clockContext)
                                        : platform::MonotonicNanoseconds();
}

// Thread 방식인지다.
inline bool EditorPrepareThreaded(const EditorAssetSource::Impl& impl) noexcept {
    return impl.config.prepareMode == EditorPrepareMode::Thread;
}

// 소스 패키지 집합(쿠킹 쪽 색인)·소스 헤더를 만든다(Initialize 3단계 — Thread면 준비 스레드가
// 부른다). 오류: 집합 Initialize·설정 해시 오류, 할당 실패.
Result<void> BuildEditorSourceSet(EditorAssetSource::Impl& impl) noexcept;

// 준비 스레드를 시작하고 시작 단계(BuildEditorSourceSet)를 기다린다(Thread). 오류: 시작 실패
// (launcher InvalidArgument는 InvalidArgument, 그 밖은 OutOfMemory)와 시작 단계 오류다 — 실패하면
// 스레드는 멈춤을 기다린다(소스 상태 파괴가 join한다).
Result<void> StartEditorPrepareThread(EditorAssetSource::Impl& impl) noexcept;

// 셸 색인이나 편집본이 바뀌었으면 스냅숏과 돌리기 테이블을 다시 만든다(Thread, 넘기기 직전 — 준비
// 스레드가 쉰다). 실패하면 다음 넘기기가 다시 만든다. 오류: 할당 실패, 색인 다시 읽기의 오류.
Result<void> RefreshEditorSnapshot(EditorAssetSource::Impl& impl) noexcept;

// 소스가 에셋 하나를 물을 때의 답이다. 저장하지 않은 편집본이나 미리보기 사본이 있으면 entry는 그
// 파일에서 읽은 항목이다(읽지 못했으면 저장된 파일이나 원본의 셸 색인 항목). path는 셸 색인의
// 경로이고, 미리보기 사본이면 사본의 논리 경로다.
struct EditorSourceEntry {
    const AssetIndexEntry* entry = nullptr;
    StringView path{};
};

// 셸 색인에서 asset을 찾고, 없으면 미리보기 사본을 찾는다(22.10절 EPS19). 오류는
// AssetIndex::FindById와 같다(원본이 색인에 없는 사본도 NotFound).
Result<EditorSourceEntry> FindEditorSourceEntry(const EditorAssetSource::Impl& impl,
                                                AssetId asset) noexcept;

// 일을 한다(준비 쪽 — 쿠킹 2–5, Cooked면 OnPrepared, 소스 집합이 연 패키지 닫기). 결과는 일 칸에만
// 쓴다.
void RunEditorJob(EditorAssetSource::Impl& impl) noexcept;

// 넘긴 일(job.active)을 준비 쪽에 맡긴다: Thread면 준비 스레드에 넘기고 돌아오며, Inline이면 그
// 자리에서 한다.
void StartEditorJob(EditorAssetSource::Impl& impl) noexcept;

// 넘긴 일이 끝났는지다(Inline이면 늘 참 — 일은 StartEditorJob 안에서 끝난다).
bool EditorJobDone(EditorAssetSource::Impl& impl) noexcept;

// 넘긴 일이 끝나기를 기다린다(시간 없음 — 완료 신호).
void WaitEditorJob(EditorAssetSource::Impl& impl) noexcept;

// 끝난 일이 있으면 거둔다(Tick·Pump·RemoveListener). 오류는 거두기의 닫기 오류뿐이다(고장 상태).
Result<void> HarvestDoneEditorJob(EditorAssetSource::Impl& impl) noexcept;

// 일이 있으면 끝을 기다려 거둔다(CookAndDeliver·RemoveListener). 오류는 HarvestDoneEditorJob과
// 같다.
Result<void> FinishEditorJob(EditorAssetSource::Impl& impl) noexcept;

// 붙은 listener가 있는지다.
inline bool HasEditorListeners(const EditorAssetSource::Impl& impl) noexcept {
    return !impl.listenerOrder.IsEmpty();
}

// 일의 listener 목록 복사본(더한 순서)에 OnPrepared를 부른다(Inline이면 호출 중 마커를 세운다 —
// Thread면 준비 스레드에서 부르고 Game 상태인 마커를 만지지 않는다).
void NotifyEditorPrepared(EditorAssetSource::Impl& impl,
                          Span<EditorAssetSourceListener* const> listeners,
                          const CookArtifactRequest& request) noexcept;

// listener들에 OnEntriesChanged를 더한 순서로 부른다(호출 중 마커를 세운다).
void NotifyEditorEntriesChanged(EditorAssetSource::Impl& impl,
                                const EditorAssetSourceClient& client,
                                Span<const CookedManifestEntry* const> removed,
                                Span<const CookedManifestEntry* const> added) noexcept;

// client Begin 본문이다(22.4절 5 "AS5d2 세부" Begin 순서).
Result<AssetPrepareHandle> BeginEditorPrepare(EditorAssetSource::Impl& impl,
                                              const EditorAssetSourceClient& client, AssetId asset,
                                              LoadPriority priority) noexcept;

// client SetPriority 본문이다(모르는 handle은 platform::Fatal).
Result<void> SetEditorPreparePriority(EditorAssetSource::Impl& impl,
                                      const EditorAssetSourceClient& client,
                                      AssetPrepareHandle handle, LoadPriority priority) noexcept;

// client Status·Release 본문이다(모르는 handle은 platform::Fatal).
AssetPrepareStatus EditorPrepareStatus(const EditorAssetSource::Impl& impl,
                                       const EditorAssetSourceClient& client,
                                       AssetPrepareHandle handle) noexcept;
void ReleaseEditorPrepare(EditorAssetSource::Impl& impl, const EditorAssetSourceClient& client,
                          AssetPrepareHandle handle) noexcept;

// client의 살아 있는 handle 수다.
usize CountEditorClientHandles(const EditorAssetSource::Impl& impl,
                               const EditorAssetSourceClient& client) noexcept;

// 테이블의 수(client·handle·상태별 기록)를 out에 채운다(누계는 impl.totals에서 온다).
void DescribeEditorPrepareTables(const EditorAssetSource::Impl& impl,
                                 EditorAssetSourceStats& out) noexcept;

// 소스 헤더(impl.header) 값의 게시기 설정이다(Initialize 정리·쿠킹이 같이 쓴다 — 빌림).
CookPublishConfig EditorPublishConfigOf(const EditorAssetSource::Impl& impl) noexcept;

// Tick 본문이다(22.4절 5 "AS5d2b 쿠킹 세부"·22.4.2 5): 끝난 일을 거두고, 고장 상태면 그 오류,
// 일이 아직 있거나 Pending 기록이 없으면 무동작, 아니면 우선순위 → Begin 순번으로 고른 기록 하나를
// 넘긴다(Inline은 그 자리에서 쿠킹하고 거둔다 — 일에 있는 기록은 고르지 않는다).
// 기록 하나의 실패는 그 기록의 Failed이고, 오류는 소스 단위 오류(패키지 닫기 실패 — 고장
// 상태)뿐이다.
Result<void> TickEditorSource(EditorAssetSource::Impl& impl) noexcept;

// 기록 하나를 쿠킹하고 끝을 기다린다(client CookAndDeliver — 넘기기 → 일 → 기다림 → 거두기).
// 일이 있으면 먼저 그 끝을 기다려 거둔다. 기록은 Cooked나 Failed가 된다. 오류는 소스 단위 오류
// (패키지 닫기 실패 — 고장 상태)뿐이다.
Result<void> CookEditorRecord(EditorAssetSource::Impl& impl, uint32 record) noexcept;

// 일에 있는 기록을 놓는다(마지막 handle을 놓음 — abandoned를 세우고 취소를 요청한다. 칸은 거둘 때
// 놓는다).
void AbandonEditorRecord(EditorAssetSource::Impl& impl, EditorPrepareRecord& record) noexcept;

// 기록에서 handle만 실패한 것(없는 에셋, 경로를 비우지 못함 등)을 에셋마다 Error 한 줄로 남기고
// 진단에 남겼다고 적는다(22.11절). 이미 남긴 것과 Cancelled는 건너뛴다.
void LogEditorHandleFailures(EditorAssetSource::Impl& impl, uint32 record) noexcept;

// client가 넘기기를 기다리는 handle인지다(살아 있음·그 client·그 기록·Ready 아님·실패 없음).
inline bool EditorHandleWaiting(const EditorPrepareHandleSlot& slot,
                                const EditorAssetSourceClient& client, uint32 record) noexcept {
    return slot.live && slot.client == &client && slot.record == record && !slot.ready &&
           slot.error == ErrorCode::None;
}

} // namespace detail

} // namespace rocks
