#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndexWatch.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/AssetPackageCloser.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <Platform/File.h>

// 에디터 에셋 세션이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.3절 STD41): 프로젝트 배치,
// AssetService(색인·에디터 패키지 집합·별칭), 마운트별 감시, 쓰기 잠금 규칙, 에셋 조작 넷(이름
// 바꾸기·이동·삭제·복제), 실행별 휴지통을 묶는 창 없는 객체다. 에디터 패키지 집합은 프로세스에
// 하나다 — 셸의 에셋 문서·자동 저장도 이 집합 위에 만든다. 게임 스레드 전용이다.
//
// 사용 예:
//   EditorAssetSessionConfig config;
//   config.projectRoot = "D:/Games/MyGame";          // 비면 엔진 전용(/Engine만)
//   config.types = &typeSession.Types();
//   config.names = &typeSession.Names();
//   config.hooks = &hooks;
//   EditorAssetSession session(allocator);
//   if (auto opened = session.Open(config); !opened) { /* ProjectOpenFailed */ }
//   // 셸 프레임마다:
//   session.Tick();                                    // 감시 Pump — 바뀌면 Revision()이 오른다
//   AssetOperationReport report(allocator);
//   (void)session.Duplicate("/Game/Rock", report);    // report.path == "/Game/Rock1"
//
// 수명: 설정의 types·names·hooks·sources·clock·scheduler는 세션보다 오래 산다. Packages()의
// 객체·Service()의 색인 항목 포인터는 Close(소멸자) 뒤 무효다. 색인 항목 포인터는 Tick·조작마다
// 바뀔 수 있다(프레임 너머로 쥐지 않는다 — Revision으로 다시 모은다).
namespace rocks::editor {

// 복제 새 이름의 시도 상한이다(넘으면 AlreadyExists — 22.3절).
inline constexpr uint32 MaxDuplicateNameAttempts = 1000;

// 세션 에셋 Registry의 문맥 id다("EDASSET" 표지).
inline constexpr ContextId EditorAssetContext{0x4544415353455400ull, 1};

// 휴지통 뿌리(마운트 뿌리의 Saved 아래)와 실행 폴더의 잠금 파일 이름이다(22.6절).
inline constexpr StringView AssetTrashDirectoryName = "AssetTrash";
inline constexpr StringView AssetTrashLockName = "Session.lock";

// 이 실행 휴지통 폴더 만들기의 시도 상한이다(새 폴더의 잠금이 Busy면 — 다른 실행의 정리 probe와
// 겹침 — guid를 새로 뽑아 다시 한다).
inline constexpr uint32 MaxTrashRunAttempts = 4;

struct EditorAssetSessionConfig {
    // 프로젝트 폴더(`*.rocksproject`가 있는 곳)다. 비면 엔진 전용 배치(`/Engine`만).
    StringView projectRoot{};
    // 엔진 폴더(`Engine`)다. 비면 HostConfig FindEngineDirectory.
    StringView engineRoot{};
    // 필수 — 세션 에셋 타입과 Name pool이다.
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    // 필수 — 에셋 타입 hook 표다(제품은 RegisterProductTypeHooks, 시험은 빈 표 — 집합의 저장·복제가
    // 표를 요구한다).
    const AssetTypeHookTable* hooks = nullptr;
    // 파일 시스템은 언제나 실제 파일 시스템이다(휴지통 실행 잠금이 OS 파일 잠금이라 같은 디스크를
    // 봐야 한다 — 시험은 디스크 임시 프로젝트를 쓴다).
    // 마운트별 변경 원천이다(null이면 세션이 PlatformAssetChangeSource를 쓴다 — 시험은 가짜).
    AssetChangeSource* sources[AssetMountCount] = {};
    // 별칭·감시 시계다(null이면 시스템 시계).
    AssetClock* clock = nullptr;
    // 색인 검색의 파일 읽기를 나눌 scheduler다(null이면 직렬).
    WorkerScheduler* scheduler = nullptr;
    // 패키지 읽기의 엔진 버전이다(비면 build::CurrentEngineVersion — 시험은 시험 패키지의 버전).
    EngineVersion engineVersion{};
};

class ROCKS_EDITORBACKEND_API EditorAssetSession {
public:
    explicit EditorAssetSession(Allocator& allocator) noexcept;
    ~EditorAssetSession() noexcept;

    EditorAssetSession(const EditorAssetSession&) = delete;
    EditorAssetSession& operator=(const EditorAssetSession&) = delete;

    // 배치 → 서비스(색인 캐시 사용, 임포터 없음 — ST8c) → Initialize → 실행별 휴지통(옛 실행
    // 폴더 정리 — 잠금 파일이 있고 그 잠금을 잡을 수 있는 것만) → 색인 캐시 쓰기(쓰기 잠금을
    // 기다리지 않고 잡을 수 있을 때만 — 감시 시작이 바뀌지 않은 파일을 다시 읽지 않게) → 마운트마다
    // 감시 Start 순서로 연다. 감시 시작 실패는 Warning이고 그 마운트는 자동 갱신 없이
    // 남는다(IsWatching이 거짓). `/Engine` 휴지통 준비 실패도 Warning이고 그 마운트 삭제는
    // 거부된다(HasTrash가 거짓 — 읽기 전용 엔진 설치). 오류: 이미 열림·types·names·hooks 중
    // 하나라도 없음 InvalidArgument, 엔진 폴더 찾기·배치·서비스 Initialize·`/Game`(엔진 전용이면
    // `/Engine`) 휴지통 준비의 오류(Error 로그 — 실패하면 열지 않은 상태로 남는다).
    Result<void> Open(const EditorAssetSessionConfig& config) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // 마운트별 감시를 Pump한다(셸 프레임마다 — UI 갱신 앞). Pump 오류는 Warning(같은 오류는 바뀔
    // 때까지 한 번)이고 다음 Tick이 다시 한다.
    void Tick() noexcept;

    // 색인 revision(AssetIndex::Revision)이다 — 바뀌면 화면이 목록을 다시 모은다.
    uint64 Revision() const noexcept;

    const ProjectLayout& Layout() const noexcept {
        return layout_;
    }

    // 프로젝트 없이 연 엔진 전용 배치인지다.
    bool IsEngineOnly() const noexcept {
        return open_ && !layout_.HasMount(AssetMount::Game);
    }

    // mount의 감시가 돌고 있는지다(시작에 실패했으면 거짓).
    bool IsWatching(AssetMount mount) const noexcept;

    // 열린 세션의 서비스·에디터 패키지 집합이다(Open 성공 뒤에만 부른다).
    AssetService& Service() noexcept {
        return *service_;
    }

    EditorPackageSet& Packages() noexcept {
        return service_->Packages();
    }

    // mount의 이 실행 휴지통 폴더(절대 경로)다(마운트가 없거나 열리지 않았으면 빈 view).
    StringView TrashDirectory(AssetMount mount) const noexcept {
        return trash_[static_cast<usize>(mount)].directory.View();
    }

    // mount에 이 실행 휴지통이 있는지다(없으면 그 마운트 삭제는 NotReady로 거부된다).
    bool HasTrash(AssetMount mount) const noexcept {
        return open_ && !TrashDirectory(mount).IsEmpty();
    }

    // 쓰기 구간을 연다(STD44). 바깥 구간이면 쓰기 잠금을 기다리지 않고 잡고(Acquire(layout, 0))
    // 감시를 한 번 Pump한다. 오류: 열리지 않음 InvalidArgument, 다른 프로세스·잠금 객체가 쥠
    // Busy(화면: "다른 프로세스(쿠킹·명령)가 프로젝트를 잠갔다"), 잠금 파일 오류.
    Result<AssetWriteScope> BeginWrite() noexcept;

    // 열린 쓰기 구간 수다(0이면 잠금을 쥐지 않는다).
    uint32 WriteDepth() const noexcept {
        return writeDepth_;
    }

    // 삭제 전에 열린 패키지를 닫을 쪽을 건다(null이면 뗀다 — 세션이 집합 상태로 닫는다). closer는
    // 걸려 있는 동안 산다.
    void SetPackageCloser(AssetPackageCloser* closer) noexcept {
        closer_ = closer;
    }

    // 조작 넷(STD48)이다. 순서: 쓰기 구간 → 열린 패키지 처리 → 서비스 → 구간 닫기. report는 처음에
    // 비우고 결과·진단·경고를 담는다.
    //
    // Rename: path(패키지 또는 논리 디렉터리)를 같은 폴더 안 newName으로 옮긴다(Move). 오류:
    // newName이 비었거나 '/'를 담음·새 경로 규칙 위반 InvalidPath / InvalidArgument, Move의 오류.
    Result<void> Rename(StringView path, StringView newName, AssetOperationReport& report) noexcept;
    // Move: source를 target으로 옮긴다(AssetService::Move — 옛 경로 별칭, 열린 패키지는 열린 채 새
    // 경로). 오류: 마운트를 넘음 InvalidArgument(진단 None), 경로 규칙 InvalidPath, BeginWrite·
    // 서비스의 오류.
    Result<void> Move(StringView source, StringView target, AssetOperationReport& report) noexcept;
    // Delete: path의 패키지를 이 실행 휴지통으로 옮긴다(AssetService::DeleteToTrash). 열려 있으면
    // 먼저 닫는다 — closer가 있으면 그것으로(discard = DiscardsChanges(mode)), 없으면 dirty일 때
    // DiscardChanges 계열만 진행하고 집합 Close로 닫는다. 저장하지 않은 새 패키지와 색인 항목이
    // 없는 missing 패키지는 닫는 것으로 끝난다(휴지통 파일 없음 — 그 id를 가리키던 별칭은 남아
    // 별칭 정리 대상이 된다). 닫기 전에 서비스가 거부할 조건(디스크 참조자·휴지통 자리 점유)을 먼저
    // 본다. 그래도 닫은 뒤 서비스가 실패하면(엔진 잠금 Busy 등) 패키지는 닫힌 채다
    // (report.closedPackage). 오류: 경로 규칙 InvalidPath, 마운트에 휴지통 없음 NotReady, dirty인데
    // 버리기 아님 Busy(report.unsavedEdits), 휴지통 자리 점유 AlreadyExists, closer·집합 Close의
    // 오류, BeginWrite·서비스의 오류(참조자가 있고 Force 아님 ReferencedBy / InvalidArgument —
    // report.referencerPaths).
    Result<void> Delete(StringView path, AssetDeleteMode mode,
                        AssetOperationReport& report) noexcept;
    // Duplicate: source를 같은 폴더의 새 이름(UE CreateUniqueAssetName 규칙 — 원래 이름부터, 끝
    // 숫자를 올리며 자릿수 0 채움, 숫자만인 이름은 `_2`부터)으로 복제한다. 후보는 색인·별칭·집합
    // 경로(새 패키지·missing)·디스크 어디에도 없어야 하고, 서비스가 DuplicatePath면 다음 후보로
    // 다시 한다. 원본이 호출 전에 열려 있지 않았으면 끝난 뒤 닫는다. 오류: 경로 규칙 InvalidPath,
    // MaxDuplicateNameAttempts를 넘음 AlreadyExists, BeginWrite·서비스의 오류.
    Result<void> Duplicate(StringView source, AssetOperationReport& report) noexcept;

    // 감시를 멈추고 서비스(집합)를 닫고 이 실행 휴지통을 지운다(되돌릴 수 없게 된다). 열리지
    // 않았으면 아무것도 하지 않는다. 열린 쓰기 구간이 있으면 Error를 남기고 잠금을 놓는다.
    void Close() noexcept;

private:
    friend class AssetWriteScope;

    // 마운트 하나의 실행 휴지통이다.
    struct TrashRun {
        explicit TrashRun(Allocator& allocator) noexcept : directory(allocator) {
        }

        String directory;
        platform::FileLock lock;
    };

    // generation은 구간을 연 세션 세대다(Close 뒤 다시 연 세션의 깊이를 옛 구간이 줄이지 않게).
    void EndWrite(uint64 generation) noexcept;
    void PumpWatches() noexcept;
    // 쓰기 잠금을 쥔 채 색인 캐시를 쓴다(마지막으로 쓴 revision과 같으면 건너뛴다).
    void FlushCache() noexcept;
    Result<void> PrepareTrash(AssetMount mount) noexcept;
    Result<void> MakeTrashRun(AssetMount mount, StringView root) noexcept;
    void RemoveTrash(AssetMount mount) noexcept;
    Result<void> StartWatches() noexcept;
    // path(정규화한 텍스트)의 열린 패키지를 삭제 전에 닫는다(열려 있지 않으면 아무것도 안 한다).
    // closedAll은 닫은 것이 저장하지 않은 새 패키지·missing이라 서비스 삭제가 필요 없음이다.
    Result<void> CloseForDelete(const LogicalPath& path, AssetDeleteMode mode,
                                AssetOperationReport& report, bool& closedAll) noexcept;
    // 복제 후보 candidate가 비어 있는지다(색인·별칭·집합·디스크).
    Result<bool> IsPathFree(const LogicalPath& candidate) noexcept;

    Allocator* allocator_;
    ProjectLayout layout_;
    UniquePtr<AssetService> service_;
    platform::FileSystem* files_ = nullptr;
    SystemAssetClock systemClock_;
    AssetClock* clock_ = nullptr;
    PlatformAssetChangeSource platformSources_[AssetMountCount];
    AssetChangeSource* sources_[AssetMountCount] = {};
    UniquePtr<AssetIndexWatch> watches_[AssetMountCount];
    ErrorCode pumpErrors_[AssetMountCount] = {};
    TrashRun trash_[AssetMountCount];
    PackageReadOptions read_;
    AssetDatabaseLock lock_;
    AssetPackageCloser* closer_ = nullptr;
    uint32 writeDepth_ = 0;
    // 열기마다 오르는 세대다(쓰기 구간이 쥔다).
    uint64 generation_ = 0;
    // 마지막으로 색인 캐시를 쓴 revision이다(아직 안 썼으면 NoFlushedRevision).
    static constexpr uint64 NoFlushedRevision = ~uint64{0};
    uint64 flushedRevision_ = NoFlushedRevision;
    bool open_ = false;
};

} // namespace rocks::editor
