#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorWorldService.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/PackagesChangeCause.h>
#include <Object/ObjectHandle.h>

namespace rocks {
struct AssetDiagnostic;
class EditorPackageSet;
struct EditorWarning;
class LogicalPath;
} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

// 편집 World 서비스 목록이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4 — 지형
// TNR21). 셸 모듈 수명 객체가 하나를 쥐고(EditorShell::WorldServices) 편집 레벨 세션 설정에
// 넣는다(EditorLevelSessionConfig::worldServices). 세션이 편집 World를 열면 StartWorld로 등록
// 순서대로 started를 부르고, 놓기 전에 EndWorld로 시작한 것만 거꾸로 ended를 부른다. World가 열린
// 동안 Add하면 그 서비스를 바로 시작하고, 토큰을 놓으면 바로 끝낸다. 게임 스레드 전용이다.
//
// 사용 예:
//   EditorWorldServices services(allocator);
//   config.worldServices = &services;            // EditorLevelSessionConfig
//   auto token = services.Add(service);          // EditorWorldService — 기능 모듈 Startup
//   if (!token) {
//       return token.Error();                    // 등록 실패 — Startup 실패
//   }
//   ...
//   token.Value().Reset();                       // 기능 모듈 Shutdown
//   // 서비스 안(콜백·기록부 구독자)에서 에셋 열기 — 40.18절 WA1:
//   auto package = services.OpenAsset(layerInfoId);  // 패키지 객체 handle(열린 패키지면 그것)
//   EditorPackageSet* set = services.AssetPackages();  // 읽기 — 40.19절 1
//   auto asset = set->Registry().FindChild(set->Access(), package.Value(), "");  // 대표 에셋
//
// 수명: 이 목록을 쓰는 세션보다 오래 산다(세션이 World를 연 채 목록이 끝나면 Fatal). 토큰은
// 목록보다 먼저 놓는다 — 남은 등록이 있으면 소멸자가 Fatal이다(남은 토큰이 나중에 부서진 목록에
// 닿는다).
class ROCKS_EDITORBACKEND_API EditorWorldServices {
public:
    // allocator는 등록 목록과 서비스 이름 사본에 쓴다(이 목록보다 오래 산다).
    explicit EditorWorldServices(Allocator& allocator) noexcept;
    ~EditorWorldServices() noexcept;

    EditorWorldServices(const EditorWorldServices&) = delete;
    EditorWorldServices& operator=(const EditorWorldServices&) = delete;

    // 서비스를 등록한다(뒤에 붙는다 — 시작 순서). 편집 World가 열려 있으면 바로 started를 부르고,
    // 실패하면 그 오류를 돌려주며 등록하지 않는다. 오류: started·ended가 비었음 InvalidArgument,
    // 서비스 콜백 안 Busy, started의 오류, 할당 실패.
    Result<EditorWorldServiceToken> Add(const EditorWorldService& service) noexcept;

    // 편집 World가 열렸다(세션 Open — 문서 등록 뒤): 등록 순서대로 started를 부른다. 하나가
    // 실패하면 앞서 시작한 것을 거꾸로 끝내고(ended), 서비스 이름과 함께 Error를 남긴 뒤 그 오류를
    // 돌려준다(World는 열리지 않은 상태로 남는다). history는 그 World 문서의 기록부다.
    // assets는 세션의 에셋 세션이다(OpenAsset이 쓴다 — started 전에 쥐고 EndWorld가 끝나면
    // 놓는다, 40.18절 2). 오류: 이미 World가 열렸거나 콜백 안 Busy, started의 오류.
    Result<void> StartWorld(World& world, TransactionHistory& history,
                            EditorAssetSession& assets) noexcept;

    // 편집 World를 놓는다(세션 Teardown 맨 앞 — 문서·기록부·World가 살아 있다): 시작한 서비스만
    // 거꾸로 ended를 부른다. 열린 World가 없으면 아무것도 하지 않는다. 콜백 안에서 부르면
    // Fatal이다.
    void EndWorld() noexcept;

    // 열린 World의 레벨 패키지 level을 저장하기 직전이다(40.17절 1 — 세션이 문서 저장 전 hook으로
    // 부른다, copy는 자동 저장 사본): 시작한 서비스의 saving을 등록 순서대로 부른다(비운 것은
    // 건너뛴다). 열린 World가 없으면 아무것도 하지 않는다. 서비스 콜백(started·ended) 안에서
    // 저장해 불리면 Fatal이다(개정 36 — 저장 전 단계를 건너뛴 저장은 병합 상태와 어긋난다).
    void NotifySaving(AssetId level, bool copy) noexcept;

    // 열린 World의 에셋 세션 패키지 집합에서 id 에셋을 연다(Docs/Design/RocksStrata 40.18절 WA1 —
    // UE TSoftObjectPtr::LoadSynchronous 자리). 이미 열렸으면 그 handle이고, 경고·진단·원본 재구성
    // hook은 EditorPackageSet::Open과 같다. started·saving 안, 기록부의 닫기 직전 통지·구독자·편집
    // 관찰자, 기록 없는 편집 구간 안에서 부를 수 있다(집합 Registry는 World Registry와 따로라 World
    // 기록부에 아무것도 남지 않는다).
    //
    // 수명: 연 패키지는 집합이 쥔다(프로젝트를 닫거나 에셋 조작이 닫을 때까지 — 부른 쪽이 놓을
    // 것은 없다). handle은 세대를 검사하므로 닫힌 뒤 Resolve가 실패한다 — 해석한 포인터를 프레임
    // 너머로 쥐지 말고 쓸 때마다 해석하고, 실패하면 다시 연다.
    //
    // 오류: 열린 World가 없음 NotReady, ended 안 Busy(에셋 조작이 패키지를 닫는 중일 수 있다 —
    // 진단은 둘 다 None), EditorPackageSet::Open의 오류(없는 id NotFound 등).
    Result<ObjectHandle> OpenAsset(AssetId id, Array<EditorWarning>* warnings = nullptr,
                                   AssetDiagnostic* failure = nullptr) noexcept;
    // 논리 경로로 연다(EditorPackageSet::Open(path) — 그 밖은 위와 같다).
    Result<ObjectHandle> OpenAsset(const LogicalPath& path,
                                   Array<EditorWarning>* warnings = nullptr,
                                   AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 World의 에셋 세션 패키지 집합이다(40.19절 1 — OpenAsset이 연 handle을 읽는 길). World가
    // 없거나 ended 안이면 null이다. 쓰임은 읽기다(Find, Registry().Resolve(Access(), handle),
    // 해석한 객체의 값). 에셋 값은 에셋 편집 기록부(AssetEditing)로 바꾼다 — 여기서 직접 쓰면
    // undo·dirty가 남지 않는다. 닫기·저장은 에셋 세션 몫이라 부르지 않는다. 해석한 포인터의 수명은
    // OpenAsset과 같다.
    //
    // 사용 예:
    //   if (EditorPackageSet* set = services.AssetPackages()) {
    //       auto layer = set->Registry().Resolve(set->Access(), handle);
    //   }
    EditorPackageSet* AssetPackages() noexcept;

    // 에셋 패키지가 바뀌었다(40.19절 2 — EditorWorldAssetNotices가 부른다): 시작한 서비스의
    // packagesChanged를 등록 순서대로 부른다(비운 것은 건너뛴다). packages가 비면 "모름"이다.
    // 열린 World가 없으면 할 일이 없고, ended 안이면 버린다(그 World는 끝나는 중이다). 서비스
    // 콜백 안에서 오면 모아 두었다가 가장 바깥 호출(StartWorld·Add — 실패해도·NotifySaving·Tick·이
    // 함수)이 콜백을 다 부른 뒤 한 번에 전달한다(모으기 할당이 실패하면 "모름"으로 바꾼다). 전달이
    // 다시 알림을 낳는 고리는 MaxNoticeRounds(16) 차례에서 끊고 남은 알림을 Error 로그와 함께
    // 버린다(이 함수에서 온 첫 전달 뒤 16 차례). cause는 그동안 ChangeCause가 답한다.
    void NotifyPackagesChanged(Span<const AssetId> packages,
                               PackagesChangeCause cause = PackagesChangeCause::Unknown) noexcept;

    // packagesChanged 안에서, 지금 알리는 변경의 까닭이다. 모아서 전달하는 알림의 까닭이 서로
    // 다르면 Unknown이다. 밖에서는 늘 Unknown이다.
    //
    // 사용 예(packagesChanged 안):
    //   if (services.ChangeCause() == PackagesChangeCause::Edited) { ... }   // tick에서 레벨을
    //   고친다
    PackagesChangeCause ChangeCause() const noexcept {
        return cause_;
    }

    // 패키지가 닫혔다(40.19절 2 — 닫기·다시 읽기·삭제, EditorWorldAssetNotices가 부른다). 바로
    // 전달하지 않고 늘 모아 두었다가 다음 바깥 호출(보통 Tick)에서 packagesChanged로 전달한다 —
    // 집합 Close 도중에 서비스가 다시 열면 삭제가 Busy로 실패하고 Reload의 다시 열기가
    // 건너뛰어진다. 열린 World가 없거나 ended 안이면 버린다.
    void NotifyPackagesClosed(Span<const AssetId> ids) noexcept;

    // 프레임 처리다(40.19절 3 — 셸 프레임 갱신이 Tryout Tick 앞에서, Tryout 세션이 없을 때
    // 부른다): 시작한 서비스의 tick을 등록 순서대로 부른다(비운 것은 건너뛴다). 열린 World가
    // 없으면 할 일이 없다. 서비스 콜백 안에서 부르면 Fatal이다.
    void Tick() noexcept;

    // 셸 프레임이 Tick을 부르지 않는 동안 대신 부른다(40.19절 3 — Tryout 세션). Tick 뒤의 첫
    // 호출만 시작한 서비스의 suspended를 등록 순서대로 부르고(비운 것은 건너뛴다), 나머지는
    // 아무것도 하지 않는다. 열린 World가 없으면 할 일이 없다. 서비스 콜백 안에서 부르면 Fatal이다.
    //
    // 사용 예(셸 프레임):
    //   if (tryout.HasSession()) { services.Suspend(); } else { services.Tick(); }
    void Suspend() noexcept;

    // 서비스 콜백을 부르는 중인지다(세션이 Open·Close·ClosePackage를 막는다).
    bool IsCalling() const noexcept {
        return calling_;
    }

    // 열린 편집 World다(없으면 nullptr).
    World* OpenWorld() const noexcept {
        return world_;
    }

    // 열린 편집 World의 실행 취소 기록이다(없으면 nullptr). World마다 할 일이 없어 서비스를
    // 등록하지 않는 모듈의 버튼이 쓴다. 포인터는 그 World가 열려 있는 동안 유효하다.
    //
    // 사용 예:
    //   if (services.OpenWorld() == world && services.OpenHistory() != nullptr) {
    //       TransactionScope scope(*services.OpenHistory(), "Set Bounds");
    //   }
    TransactionHistory* OpenHistory() const noexcept {
        return history_;
    }

    // 등록 수다.
    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    friend class EditorWorldServiceToken;

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator) {
        }

        uint64 handle = EditorWorldServiceToken::NoHandle;
        String name;
        Result<void> (*started)(void* context, World& world,
                                TransactionHistory& history) noexcept = nullptr;
        void (*ended)(void* context, World& world) noexcept = nullptr;
        void (*saving)(void* context, World& world, AssetId level, bool copy) noexcept = nullptr;
        void (*packagesChanged)(void* context, World& world,
                                Span<const AssetId> packages) noexcept = nullptr;
        void (*tick)(void* context, World& world) noexcept = nullptr;
        void (*suspended)(void* context, World& world) noexcept = nullptr;
        void* context = nullptr;
        ModuleLease lease{};
        // 열린 World에 started가 성공했는지다.
        bool running = false;
    };

    // 토큰이 놓였다: 콜백 안이면 Fatal, 열린 World에서 시작한 것이면 ended 뒤 뺀다.
    void Release(uint64 handle) noexcept;

    // ended를 부른다(calling_·ending_ 표시).
    void EndEntry(Entry& entry) noexcept;

    // OpenAsset이 열 수 있는지다(None이면 연다).
    ErrorCode OpenAssetBlock() const noexcept;

    // 콜백 안에서 온 변경 알림을 모은다(할당 실패면 "모름").
    void QueuePackages(Span<const AssetId> packages, PackagesChangeCause cause) noexcept;

    // 시작한 서비스의 packagesChanged를 부른다.
    void DispatchPackages(Span<const AssetId> packages, PackagesChangeCause cause) noexcept;

    // 콜백 밖이면 모은 알림을 전달한다(전달 중 다시 모인 것도 — MaxNoticeRounds까지).
    void FlushPackages() noexcept;

    Allocator* allocator_;
    Array<Entry> entries_;
    World* world_ = nullptr;
    TransactionHistory* history_ = nullptr;
    // 열린 World의 에셋 세션이다(StartWorld가 쥔다 — OpenAsset).
    EditorAssetSession* assets_ = nullptr;
    uint64 nextHandle_ = EditorWorldServiceToken::NoHandle + 1;
    bool calling_ = false;
    // 마지막 Tick 뒤에 Suspend가 왔다.
    bool suspended_ = false;
    // ended를 부르는 중인지다(OpenAsset Busy — 40.18절 3).
    bool ending_ = false;
    // 콜백 안에서 온 변경 알림이다(40.19절 2): 모은 패키지, 모은 것이 있는지, "모름"인지.
    Array<AssetId> pendingPackages_;
    bool pending_ = false;
    bool pendingUnknown_ = false;
    PackagesChangeCause pendingCause_ = PackagesChangeCause::Unknown;
    // 지금 전달하는 알림의 까닭이다.
    PackagesChangeCause cause_ = PackagesChangeCause::Unknown;
};

} // namespace rocks::editor
