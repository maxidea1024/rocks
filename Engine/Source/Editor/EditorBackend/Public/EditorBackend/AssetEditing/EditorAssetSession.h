#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetImportArguments.h>
#include <AssetDatabase/AssetIndexWatch.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/DuplicateNameSequence.h>
#include <AssetDatabase/PluginTypeOwners.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/NumericLimits.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetImporterSwitch.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorBackend/AssetEditing/AssetOperationGroup.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/AssetPackageCloser.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <EditorBackend/AssetEditing/EditorImportChoice.h>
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

class AssetEditing;

// 세션 에셋 Registry의 문맥 id다("EDASSET" 표지).
inline constexpr ContextId EditorAssetContext{0x4544415353455400ull, 1};

// 휴지통 뿌리(마운트 뿌리의 Saved 아래)와 실행 폴더의 잠금 파일 이름이다(22.6절).
inline constexpr StringView AssetTrashDirectoryName = "AssetTrash";
inline constexpr StringView AssetTrashLockName = "Session.lock";

// 이 실행 휴지통 폴더 만들기의 시도 상한이다(새 폴더의 잠금이 Busy면 — 다른 실행의 정리 probe와
// 겹침 — guid를 새로 뽑아 다시 한다).
inline constexpr uint32 MaxTrashRunAttempts = 4;

// AdvancedCopy 항목 하나다(Docs/Design/AssetSystem 7.1절 26 A2k). source는 원본 논리 경로(열린
// 패키지·저장하지 않은 새 패키지·색인 항목 — 별칭은 따르지 않는다), target은 사본의 정확한 새
// 논리 경로(프로젝트 소유 마운트 아래 — 4.8절 4, 비어 있어야 한다)다. 문자열은 부르는 동안만
// 읽는다.
struct AssetCopyRequest {
    StringView source{};
    StringView target{};
};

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
    // 마운트별 변경 원천이다(자리는 AssetMountIndex — 플러그인은 이름 키 순서로 2부터). 짧거나 그
    // 자리가 null이면 세션이 PlatformAssetChangeSource를 만들어 쓴다(시험은 가짜). 배열은 Open
    // 동안만 읽고 원천은 세션보다 오래 산다.
    Span<AssetChangeSource* const> sources{};
    // 별칭·감시 시계다(null이면 시스템 시계).
    AssetClock* clock = nullptr;
    // 색인 검색의 파일 읽기를 나눌 scheduler다(null이면 직렬).
    WorkerScheduler* scheduler = nullptr;
    // 패키지 읽기의 엔진 버전이다(비면 build::CurrentEngineVersion — 시험은 시험 패키지의 버전).
    EngineVersion engineVersion{};
    // 임포터 표다(Docs/Design/RocksStrata 23장 STD51 — 제품은 RegisterProductImporters로 채운
    // 표, 시험은 시험 임포터). null이면 Import·Reimport는 InvalidArgument다. 표는 세션보다 오래
    // 산다(세션 types에 묶인 표).
    AssetImporterTable* importers = nullptr;
    // 원본 하나의 임포터 선택 번역기다(제품은 TranslateTextureImportArguments — DDS 머리의 차원).
    // 없으면 확장자 기본 임포터만 쓴다.
    AssetImportTranslator importTranslator{};
    // 새 레벨(CreateLevel — NewLevelAsset)에 둘 WorldSettings 클래스다(Docs/Design/WorldSettings
    // 4.1절 — 프로젝트 설정 클래스, types에 등록된 것). 비면 WorldSettings다.
    TypeId worldSettingsType{};
    // 참이면 패키지 집합이 엔진 소유 마운트(`/Engine`과 엔진 플러그인)의 패키지를 쓰기 보호로 열고
    // 거기에 새 패키지를 만들지 않는다(EditorPackageSetConfig::protectEngineContent —
    // Docs/Design/MaterialEditor 5.7절 ME1b4 세부 1). 편집기 창(ShellAssets)이 켠다. 엔진 콘텐츠를
    // 쓰는 도구·시험은 끈 채로 둔다.
    bool protectEngineContent = false;
};

class ROCKS_EDITORBACKEND_API EditorAssetSession {
public:
    explicit EditorAssetSession(Allocator& allocator) noexcept;
    ~EditorAssetSession() noexcept;

    EditorAssetSession(const EditorAssetSession&) = delete;
    EditorAssetSession& operator=(const EditorAssetSession&) = delete;

    // 배치 → 켜진 플러그인의 콘텐츠 마운트(AssetSystem 4.8절 1) → 서비스(색인 캐시 사용, 설정의
    // 임포터 표 — 23장 STD51) → Initialize → 실행별 휴지통(옛 실행 폴더 정리 — 잠금 파일이 있고 그
    // 잠금을 잡을 수 있는 것만) → 색인 캐시 쓰기(쓰기 잠금을 기다리지 않고 잡을 수 있을 때만 — 감시
    // 시작이 바뀌지 않은 파일을 다시 읽지 않게) → 마운트마다 감시 Start 순서로 연다. 감시 시작
    // 실패는 Warning이고 그 마운트는 자동 갱신 없이 남는다(IsWatching이 거짓). 엔진 휴지통 준비
    // 실패도 Warning이고 엔진 소유 마운트의 삭제는 거부된다(HasTrash가 거짓 — 읽기 전용 엔진 설치).
    // 오류: 이미 열림·types·names·hooks 중 하나라도 없음 InvalidArgument, 엔진 폴더
    // 찾기·배치·플러그인 해석(MountProjectPlugins)·서비스 Initialize·프로젝트(엔진 전용이면 엔진)
    // 휴지통 준비의 오류(Error 로그 — 실패하면 열지 않은 상태로 남는다).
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

    // 패키지 집합이 쓰는 타입 표와 이름 표다(설정의 것 — Open 성공 뒤에만 부른다). 집합의 패키지를
    // 임시 World에 여는 도구가 같은 표를 써야 한다.
    TypeRegistry& Types() noexcept {
        return *types_;
    }

    NamePool& Names() noexcept {
        return *names_;
    }

    // mount의 이 실행 휴지통 폴더(절대 경로)다(마운트가 없거나 열리지 않았으면 빈 view). 소유자가
    // 같은 마운트는 폴더 하나를 같이 쓴다(파일 이름이 에셋 id라 겹치지 않는다).
    StringView TrashDirectory(AssetMount mount) const noexcept {
        return layout_.HasMount(mount) ? TrashOf(layout_.MountOwner(mount)).directory.View()
                                       : StringView();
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

    // 닫을 수 없는 에셋(다른 열린 패키지가 가리킨다)을 열린 채 재임포트할 때 쓸 편집 기반을 건다
    // (Docs/Design/Font 14.6절 4). 이 세션 집합(Packages)의 것이어야 한다. null이면 뗀다: 그런
    // 재임포트는 Busy와 진단 ReferencedBy로 거부한다. editing은 걸려 있는 동안 산다.
    //
    // 사용 예(셸):
    //   session.SetReimportEditing(&editing);   // 편집 기반을 시작한 뒤
    //   ... session.SetReimportEditing(nullptr); // 편집 기반을 부수기 전
    void SetReimportEditing(AssetEditing* editing) noexcept {
        reimportEditing_ = editing;
    }

    AssetEditing* ReimportEditing() const noexcept {
        return reimportEditing_;
    }

    // 조작 넷(STD48)이다. 순서: 쓰기 구간 → 열린 패키지 처리 → 서비스 → 구간 닫기. report는 처음에
    // 비우고 결과·진단·경고를 담는다. 성공하면 되돌리기 단계 하나를 남긴다(report.recorded — 묶음
    // 안이면 묶음 기록에 붙는다).
    //
    // Rename: path(패키지 또는 논리 디렉터리)를 같은 폴더 안 newName으로 옮긴다(Move). 오류:
    // newName이 비었거나 '/'를 담음·새 경로 규칙 위반 InvalidPath / InvalidArgument, Move의 오류.
    Result<void> Rename(StringView path, StringView newName, AssetOperationReport& report) noexcept;
    // Move: source를 target으로 옮긴다(AssetService::Move — 옛 경로 별칭, 열린 패키지는 열린 채 새
    // 경로). 프로젝트 소유 마운트끼리는 마운트를 넘을 수 있다(AssetSystem 4.8절 7). 오류: 엔진 소유
    // 마운트가 끼는데 마운트를 넘음 InvalidArgument(진단 None), 옮긴 뒤의 참조 방향이 금지됨
    // CrossMountReference / InvalidArgument(report.moveConflicts에 어긴 참조 모두), 경로 규칙
    // InvalidPath, BeginWrite·서비스의 오류.
    //
    // peers는 같은 동작에서 함께 옮기는 에셋이다(여러 개 옮기기 — AssetSystem 4.8절 7,
    // CollectMovePeers로 만든다). 참조 방향을 볼 때 도착한 것으로 본다. 묶음 안에서 부르고, 하나가
    // 실패하면 RevertGroupStep으로 앞의 이동을 되돌린다.
    Result<void> Move(StringView source, StringView target, AssetOperationReport& report,
                      Span<const AssetMovePeer> peers = {}) noexcept;
    // path(패키지 또는 논리 디렉터리)를 arrival 마운트로 옮길 때의 peers를 out에 붙인다(디스크에
    // 있는 패키지만 — 저장하지 않은 새 패키지의 참조는 첫 저장이 본다). 마운트를 넘지 않으면
    // 아무것도 붙이지 않는다. 오류: 열리지 않음·경로 규칙 위반 InvalidArgument, 할당 실패.
    Result<void> CollectMovePeers(StringView path, AssetMount arrival,
                                  Array<AssetMovePeer>& out) noexcept;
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
    //
    // peers는 같은 동작에서 함께 지우는 에셋 id다(여러 개 삭제 — 22.5절 ST8a5b 4): 디스크 참조자가
    // 모두 peers면 같은 쓰기 구간에서 force로 지운다(`/Engine`은 늘 Force가 있어야 한다).
    Result<void> Delete(StringView path, AssetDeleteMode mode, AssetOperationReport& report,
                        Span<const AssetId> peers = {}) noexcept;
    // Duplicate: source를 같은 폴더의 새 이름(UE CreateUniqueAssetName 규칙 — 원래 이름부터, 끝
    // 숫자를 올리며 자릿수 0 채움, 숫자만인 이름은 `_2`부터)으로 복제한다. 후보는 색인·별칭·집합
    // 경로(새 패키지·missing)·디스크 어디에도 없어야 하고, 서비스가 DuplicatePath면 다음 후보로
    // 다시 한다. 원본이 호출 전에 열려 있지 않았으면 끝난 뒤 닫는다. 오류: 경로 규칙 InvalidPath,
    // MaxDuplicateNameAttempts를 넘음 AlreadyExists, BeginWrite·서비스의 오류.
    Result<void> Duplicate(StringView source, AssetOperationReport& report) noexcept;
    // Copy: source를 targetDirectory(논리 디렉터리 — 마운트 뿌리 `/Game` 포함) 안으로 복제한다
    // (Docs/Design/RocksStrata 36장 36.3절 21 — 끌어 놓기 Copy Here, UE
    // AssetViewUtils::CopyAssets). 이름은 원래 이름부터 Duplicate와 같은 규칙의 첫 빈 이름이고,
    // 사본은 새 id다(원본의 메모리 상태 — 열려 있으면 편집 포함). 기록 종류는 Duplicate다(undo는
    // 사본을 휴지통으로). 다른 마운트로도 복사한다(`/Engine` → `/Game`). Duplicate(source)는
    // Copy(source, source 디렉터리)와 같다.
    //
    // 사용 예:
    //   AssetOperationReport report(allocator);
    //   if (session.Copy("/Engine/Rocks/Granite", "/Game/Props", report)) { /* report.path */ }
    //
    // 오류는 Duplicate와 같다(targetDirectory가 경로 규칙을 어기면 InvalidPath / InvalidArgument).
    Result<void> Copy(StringView source, StringView targetDirectory,
                      AssetOperationReport& report) noexcept;
    // AdvancedCopy: items의 원본을 각 대상 경로로 복사하고, 사본 안에서 함께 복사한 원본을 가리키는
    // 참조(import·Soft 값)를 그 사본으로 고친다(Docs/Design/AssetSystem 7.1절 26 A2k — Asset
    // Browser Advanced Copy Here, UE UAssetToolsImpl::AdvancedCopyPackages). 사본은 원본의 메모리
    // 상태다(Copy와 같다 — 이 호출이 연 원본은 끝에서 닫는다).
    //
    // 쓰기 전에 모두 본다: 열림·항목 있음, 원본·대상 경로 규칙(InvalidPath 진단), 대상이 `/Game`
    // 아래, 대상끼리 비교 키 겹침, 같은 원본 둘 — 모두 InvalidArgument. 원본을 찾지 못함
    // NotFound, 대상 점유(IsPathAvailable과 같은 판정) AlreadyExists다(report.path = 그 경로).
    // 그다음 항목마다 새 id를 미리 정하고(원본 id → 새 id 바꾸기 표) 한 쓰기 구간에서 차례로
    // 복제해 단계마다 Duplicate 단계를 기록 하나에 남긴다(undo는 사본 모두를 휴지통으로, redo는
    // 같은 id로 — 사본끼리의 참조가 다시 맞는다). 실패하면 이번에 만든 사본을 모두 되돌리고(이번
    // 사본들이 서로의 peers다) 기록 없이 그 오류다(report.path = 실패한 원본, report.diagnostic,
    // report.copied 빔). 사본의 단계를 기록하지 못하면 그 사본을 바로 지우고 실패(OutOfMemory)로
    // 되돌린다. prefab 사본의 본문·구성 참조, 레벨 사본의 prefab 배치와 함께 복사한 레벨의 Actor를
    // 가리키는 값은 묶음 사본을 따른다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9).
    // 되돌리기가 실패하면 Error 로그(원인 진단·경로)를 남기고 되돌리지 못한 사본을 report.copied에,
    // report.recorded를 참으로 둔다(그 단계는 기록 하나로 남아 undo로 지운다). 성공하면
    // report.copied가 사본(항목 차례)이다.
    //
    // 사용 예:
    //   const AssetCopyRequest items[] = {{"/Game/Props/Rock", "/Game/Kit/Rock"},
    //                                     {"/Game/Mats/M", "/Game/Kit/Mats/M"}};
    //   AssetOperationReport report(allocator);
    //   if (session.AdvancedCopy(items, report)) { /* report.copied */ }
    Result<void> AdvancedCopy(Span<const AssetCopyRequest> items,
                              AssetOperationReport& report) noexcept;
    // path부터 복제 이름 규칙(DuplicateNameSequence) 후보 중 비었고(색인·별칭·집합·디스크 — 복제와
    // 같은 판정) reserved 비교 키(LogicalPath::Key — 부르는 쪽이 곧 쓸 경로)와 다른 첫 경로를 out에
    // 쓴다(정규화한 텍스트 — path 자체가 비었으면 path, 단 이름이 숫자만이면 첫 후보부터
    // `<이름>_2`다). 쓰기 구간을 열지 않는다(그 사이 생긴
    // 점유는 뒤 연산이 AlreadyExists로 거부한다). Asset Browser 임포트의 Keep Both·색인 밖 점유가
    // 쓴다(23장 23.4절 세부 3). 오류: 열리지 않음 InvalidArgument, 경로 규칙 InvalidPath /
    // InvalidArgument, MaxDuplicateNameAttempts를 넘음 AlreadyExists, 색인·별칭·디스크 조회의 오류.
    Result<void> FindFreePath(StringView path, Span<const StringView> reserved, String& out,
                              AssetOperationReport& report) noexcept;
    // path(논리 경로) 자체가 비었는지다(색인·별칭·집합·디스크 — FindFreePath·복제와 같은 판정, 다른
    // 후보는 보지 않는다). 쓰기 구간을 열지 않는다. 사용자가 고른 이름을 그대로 써야 하는 곳(New
    // Level — Docs/Design/RocksStrata 38장 세부 4)이 쓴다. 오류: 열리지 않음 InvalidArgument, 경로
    // 규칙 InvalidArgument(report.diagnostic InvalidPath), 색인·별칭·디스크 조회의 오류.
    //
    // 사용 예:
    //   auto free = session.IsPathAvailable("/Game/Maps/2024", report);
    //   if (free && !free.Value()) { /* 이미 쓰는 경로 */ }
    Result<bool> IsPathAvailable(StringView path, AssetOperationReport& report) noexcept;

    // CreateAsset: path(`/Game` 아래 논리 경로)에 대표 타입 type의 새 에셋을 만들어 init으로 채우고
    // 바로 저장한 뒤 닫는다(Docs/Design/MaterialEditor 5.8절 끝 — Asset Browser 새로 만들기, UE
    // UFactory::FactoryCreateNew 뒤 저장). path가 차 있으면 복제 이름 규칙(DuplicateNameSequence —
    // `NewAsset`, `NewAsset1`…)의 첫 빈 경로를 쓴다(IsPathFree — 색인·별칭·집합·디스크). init은
    // 쓰기 구간 안·저장 전에 한 번 불린다(비어 있으면 대표 객체는 타입 기본값 그대로). 이 첫 저장은
    // 저장 전 hook을 지나지 않는다(AssetEditing 밖 — 5.4절). 성공하면 report.path·id가 만든
    // 에셋이고 Create 단계 하나를 남긴다(되돌리기 = 휴지통 삭제, 다시 하기 = 되살리기 — 복제와
    // 같다). init 다음에 타입 hook의 원본 재구성(까닭 New)과 설정 정규화를 부른다(asset-new와
    // 같다 — Docs/Design/RocksStrata 33.12절 16). init이나 hook이나 저장이 실패하면 새 패키지를
    // 집합에서 닫는다(저장 전이라 파일·색인에 남지 않는다).
    //
    // choice가 Exact면 path 그대로 만든다. 차 있으면 AlreadyExists(진단 DuplicatePath)다.
    //
    // 오류: 열리지 않음·type 0·대상 마운트가 `/Game`이 아님 InvalidArgument(진단 None), 경로 규칙
    // InvalidPath, MaxDuplicateNameAttempts를 넘음 AlreadyExists, BeginWrite·EditorPackageSet::
    // Create·init·hook·저장의 오류(진단은 report.diagnostic — init은 args.failure에 남긴다).
    //
    // 사용 예:
    //   const auto init = AssetCreateInitializer::CreateLambda(
    //       [](const AssetCreateInitArgs& args) noexcept { return FillDefaults(args); });
    //   AssetOperationReport report(allocator);
    //   if (session.CreateAsset("/Game/Materials/M_New", materialType, init, report)) {
    //       open(report.id);
    //   }
    Result<void> CreateAsset(StringView path, TypeId type, const AssetCreateInitializer& init,
                             AssetOperationReport& report,
                             AssetNameChoice choice = AssetNameChoice::FirstFree) noexcept;

    // CreateAssetFrom: CreateAsset과 같지만 새 에셋이 source 에셋의 사본에서 시작한다(UE
    // DuplicateObject로 만든 새 에셋 — 지형 layer info, Docs/Design/Terrain 8.10.4절). 사본은
    // 원본의 메모리 상태다(Copy와 같다). init은 사본의 대표 객체를 받고, 그 뒤 저장하고 닫는다.
    // 기록은 Create 단계 하나라 되돌리기 한 번에 사본이 휴지통으로 간다. init이나 저장이 실패하면
    // 사본을 휴지통으로 보내고 그 오류다(보내지 못하면 Error 로그를 남기고 사본이 남는다). 원본이
    // 닫혀 있었으면 끝에서 다시 닫는다.
    //
    // 오류: CreateAsset의 경로 규칙과 이름 규칙(choice도 같다), source를 찾지 못함
    // NotFound, 서비스 복제의 오류, init과 저장의 오류.
    //
    // 사용 예:
    //   if (session.CreateAssetFrom("/Game/Terrain/LI_Default", "/Game/Terrain/Grass_LayerInfo",
    //                               init, report)) {
    //       use(report.id);
    //   }
    Result<void> CreateAssetFrom(StringView source, StringView path,
                                 const AssetCreateInitializer& init, AssetOperationReport& report,
                                 AssetNameChoice choice = AssetNameChoice::FirstFree) noexcept;

    // CreateLevel: path에 새 빈 레벨(LevelAsset)을
    // 만든다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD68 — Asset Browser "New Level").
    // CreateAsset(path, LevelAsset, init)이고 init은 FillNewLevelAsset(Level 하나와 세션 설정
    // WorldSettings 클래스의 WorldSettings)이다. 세션 types에 World·LevelAssets 타입이 등록돼
    // 있어야 한다. 오류는 CreateAsset과 같다(init 오류는 FillNewLevelAsset의 것).
    //
    // 사용 예:
    //   AssetOperationReport report(allocator);
    //   if (session.CreateLevel("/Game/Maps/NewLevel", report)) { open(report.id); }
    Result<void> CreateLevel(StringView path, AssetOperationReport& report,
                             AssetNameChoice choice = AssetNameChoice::FirstFree) noexcept;

    // AddFolder: 논리 경로 폴더 path("/Game/Props/NewFolder")를 디스크에 만들고(없는 부모 포함)
    // 색인 폴더 목록에 기록한다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 3 — UE AddPath,
    // AssetIndex::AddFolder). 쓰기 구간 안에서 하고(쌓인 감시 변경을 먼저 반영한다) Revision이
    // 오른다. 되돌리기 기록에는 넣지 않는다(UE 폴더 만들기도 undo가 없다). 오류: 열리지 않음
    // InvalidArgument, BeginWrite의 오류, AssetIndex::AddFolder의 오류(규칙 위반 InvalidArgument·
    // 이미 있음 AlreadyExists·디스크 오류).
    //
    // 사용 예:
    //   if (auto added = session.AddFolder("/Game/Props/NewFolder"); !added) { /* 알림 */ }
    Result<void> AddFolder(StringView path) noexcept;

    // RemoveFolder: 빈 폴더 path("/Game/Props/Old") 하나를 디스크와 색인 폴더 목록에서 지우고
    // RemoveFolder 단계 하나를 남긴다(Docs/Design/RocksStrata 36.3절 11
    // — UE DeleteEmptyFolderFromDisk·RemovePath, AssetIndex::RemoveFolder). 묶음 안이면 묶음 기록에
    // 붙는다. 되돌리기는 폴더를 다시 만들고(그 자리가 이미 디렉터리면 성공), 다시 하기는 같은
    // 지우기다(기록이 이미 없으면 성공). 하위 폴더는 부르는 쪽이 깊은 것부터 하나씩 지운다. 마운트
    // 제한은 부르는 쪽 몫이다(Asset Browser는 `/Game`만). 성공하면 report.path가 지운 폴더 기록의
    // 논리 경로다(디스크 이름 그대로).
    // 오류: 열리지 않음 InvalidArgument, 경로 규칙 InvalidPath(진단), BeginWrite의 오류, 그 아래에
    // 색인에 없는 열린 패키지(저장하지 않은 새 패키지·missing)가 있음 AlreadyExists(report.id가
    // 그 id), AssetIndex::RemoveFolder의 오류(기록 없음 NotFound·아래에 항목·폴더·에셋이 아닌
    // 파일이 있음 AlreadyExists·디스크 오류).
    //
    // 사용 예:
    //   AssetOperationReport report(allocator);
    //   if (!session.RemoveFolder("/Game/Props/Old", report)) { /* 알림 */ }
    Result<void> RemoveFolder(StringView path, AssetOperationReport& report) noexcept;

    // 임포트를 할 수 있는지다(열렸고, `/Game`이 있고(엔진 전용 아님), 임포터 표가 있다 — 23장
    // STD51·STD52).
    bool CanImport() const noexcept {
        return open_ && importers_ != nullptr && !IsEngineOnly();
    }

    // path의 에셋에 원본 파일을 처음 넣을 수 있는지다(Docs/Design/AssetSystem 7.1절 32): 색인에
    // 있고 임포트 기록이 없으며, 그 타입을 채우는 임포터(AssetImporterInfo::fillsExistingAsset)가
    // 있다. 쓰기 보호는 부르는 쪽이 본다.
    //
    // 사용 예(에셋 메뉴의 "Import..."):
    //   if (session.CanImportInto("/Game/Physics/Ground")) {
    //       (void)session.Reimport("/Game/Physics/Ground", file, false, report);
    //   }
    bool CanImportInto(StringView path) const noexcept;

    // 임포터 표다(없으면 null — 파일 열기 대화상자의 형식 필터).
    const AssetImporterTable* Importers() const noexcept {
        return importers_;
    }

    // sourceFile(절대 OS 경로)을 새로 임포트할 때 고를 임포터다(23.4절 — 번역기가 고른 이름, 없으면
    // 확장자 기본). 고를 수 없으면 null이다(표 없음·기본 확장자 없음·번역 실패 — 번역 실패는
    // Warning). 번역기가 원본 머리를 읽을 수 있다(DDS).
    const AssetImporter* FindImporter(StringView sourceFile) noexcept;
    // PreviewImport: sourceFile을 무엇으로 가져올지 답한다(AssetService::PreviewImport — 임포터,
    // 하나로·시퀀스로 가져오는 짝, 이어지는 번호의 파일들). 번역기가 고른 임포터면 짝과 파일이
    // 없다. 오류: 고를 수 없음 NotFound, 번역 실패(Warning), 할당 실패.
    Result<void> PreviewImport(StringView sourceFile, AssetImportPreview& out) noexcept;
    // PreviewImportOptions: 임포트 창의 내용이다(AssetService::PreviewImportOptions 통과 — 원본을
    // 읽는다). importer는 previewsOptions인 임포터다. 오류의 진단은 report.diagnostic이다.
    //
    // 사용 예:
    //   AssetImportPreview preview(allocator);
    //   AssetImportOptionPreview options(allocator);
    //   if (session.PreviewImport(file, preview) && preview.importer->Info().previewsOptions &&
    //       session.PreviewImportOptions(file, *preview.importer, preview.numberedFiles.View(),
    //                                    options, report)) { /* 창을 연다 */ }
    Result<void> PreviewImportOptions(StringView sourceFile, AssetImporter& importer,
                                      Span<const AssetImportNumberedFile> numberedFiles,
                                      AssetImportOptionPreview& out,
                                      AssetOperationReport& report) noexcept;
    // path의 기록 임포터가 재임포트 도중 진행을 알리고 취소를 받는지다(하나짜리 재임포트에도 취소
    // 단추를 보인다 — AssetImporterInfo::reportsProgress). 색인에 없거나 임포터를 모르면 거짓이다.
    bool ReimportReportsProgress(StringView path) const noexcept;

    // Import: sourceFile(절대 OS 경로 — 원본 하나)을 targetPath(`/Game` 아래 논리 경로 — 새
    // 패키지)로 임포트한다(23장 STD51·23.3절 4). 쓰기 구간 → 임포터 선택(FindImporter와 같은 규칙,
    // 번역 원본·옵션 대입 포함) → AssetService::Import. 성공하면 report.path·id = 주 출력,
    // report.imported = 만든 패키지 경로(주 출력, 추가 출력, 독립 에셋 순서 — 각각 임포터 순서,
    // 독립 에셋 수는 report.companionCount)이고, 만든
    // 패키지마다 Import 단계를 기록 하나에 남긴다(묶음 안이면 대기 기록에). 서비스 경고는
    // report.warnings다. 오류: 열리지 않음·임포터 표 없음·대상 마운트가 `/Game`이 아님
    // InvalidArgument(진단 None), 대상 경로 규칙 InvalidPath, 임포터를 고를 수 없음
    // UnsupportedSourceFormat / Unsupported, BeginWrite·서비스의 오류(진단은 report.diagnostic).
    // choice가 비지 않으면 번역기를 부르지 않고 그 임포터와 옵션으로 가져온다(23.10절 — 임포트
    // 창). 임포터 이름이 표에 없으면 UnsupportedSourceFormat / NotFound다.
    Result<void> Import(StringView sourceFile, StringView targetPath,
                        AssetOperationReport& report) noexcept {
        return Import(sourceFile, targetPath, {}, report);
    }

    Result<void> Import(StringView sourceFile, StringView targetPath,
                        const EditorImportChoice& choice, AssetOperationReport& report) noexcept;
    // Reimport: path의 소유 기록대로 다시 임포트한다(id·경로 유지 — 되돌리기 기록을 남기지 않는다,
    // 23장 STD51). newSource가 비지 않으면 그 파일이 새 원본 전체다(원본 바꾸기 — 역할 없는 원본
    // 하나, "Reimport with New File"·충돌 Overwrite). 기록 출력(주 출력과 같은 owner의 색인 항목)이
    // 열려 있으면 먼저 닫는다 — dirty인데 discardChanges가 거짓이면 Busy와 report.unsavedEdits,
    // 닫기는 closer가 있으면 그것으로. report.path·id는 주 출력, report.imported는 결과의 주
    // 출력·추가 출력 경로다. 오류: 열리지 않음·표 없음 InvalidArgument, 경로 규칙 InvalidPath,
    // Busy(dirty·closer 거부), BeginWrite·서비스의 오류(기록 없음·참조 기록 InvalidArgument 등).
    // options는 기록한 옵션 위에 덧씌울 대입이다(23.10절 — 충돌 Overwrite가 창에서 고른 값).
    // 임포트 기록이 없는 에셋도 CanImportInto가 참이고 newSource를 주면 처음 임포트한다.
    // 닫아야 할 출력을 그 밖의 열린 패키지가 가리키면(열린 Font가 쓰는 FontFace) 닫을 수 없다.
    // SetReimportEditing으로 건 편집 기반이 있으면 ReimportOpen으로 하고 report.keptOpen이 참이다:
    // 저장하지 않은 편집을 버리지 않고, 저장하지 않는다. 없으면 Busy와 진단 ReferencedBy다.
    Result<void> Reimport(StringView path, StringView newSource, bool discardChanges,
                          AssetOperationReport& report) noexcept {
        return Reimport(path, newSource, {}, discardChanges, report);
    }

    Result<void> Reimport(StringView path, StringView newSource,
                          Span<const reflection_text::TextAssignment> options, bool discardChanges,
                          AssetOperationReport& report) noexcept;
    // ReimportOpen: path를 닫지 않고 열린 객체에 다시 임포트한다(Docs/Design/MeshEditor 10.11절 —
    // 에셋 편집기의 Reimport 단추). 저장하지 않은 편집을 버리지 않고, 저장하지 않는다. 고친
    // 패키지는 열린 채 dirty로 남고, 전체가 실행 취소 기록 하나("Reimport <이름>")다. editing은 이
    // 세션 집합(Packages)의 편집 기반이다. newSource가 비지 않으면 그 파일이 새 원본이다(Reimport와
    // 같다). report는 Reimport와 같은 칸을 채운다(닫은 패키지·버린 편집은 늘 거짓이다). 에셋 조작
    // 기록(History)에는 넣지 않는다 — 파일을 바꾸지 않는다.
    //
    // 실패하면 값을 되돌리고 이번에 연·만든 패키지를 닫는다. 되돌리거나 닫지 못한 것은 Error 로그를
    // 남기고 열린 채 둔다. 돌려주는 오류는 처음 실패다. 오류: 열리지 않음·표 없음·다른 집합의
    // editing InvalidArgument, 경로 규칙 InvalidPath, editing.CheckIdle의 오류, BeginWrite·
    // AssetService::ReimportOpen의 오류(진단은 report.diagnostic), 기록할 수 없는 객체 Unsupported.
    //
    // 사용 예:
    //   AssetOperationReport report(allocator);
    //   if (auto done = session.ReimportOpen("/Game/Rock", {}, editing, report); !done) { ... }
    //   ... 사용자가 Ctrl+Z를 누르면 editing.History().Undo() ...
    // options는 Reimport와 같다. 끌기나 열린 편집 때문에 시작하지 못하면 Busy와
    // report.editInProgress다.
    //
    // change는 임포터를 이름으로 고르고, 같은 실행 취소 기록에 앞뒤 편집을 묶는다(Docs/Design/Font
    // 17.6절). 더해지는 오류: change.edits의 오류, AssetService::ReimportOpen의 importer 오류.
    // 이번에 만든 출력은 실행 취소하면 저장할 것에서 빠지고 다시 하면 돌아온다.
    Result<void> ReimportOpen(StringView path, StringView newSource, AssetEditing& editing,
                              AssetOperationReport& report) noexcept {
        return ReimportOpen(path, newSource, {}, {}, editing, report);
    }

    Result<void> ReimportOpen(StringView path, StringView newSource,
                              Span<const reflection_text::TextAssignment> options,
                              AssetEditing& editing, AssetOperationReport& report) noexcept {
        return ReimportOpen(path, newSource, options, {}, editing, report);
    }

    Result<void> ReimportOpen(StringView path, StringView newSource,
                              Span<const reflection_text::TextAssignment> options,
                              const AssetImporterSwitch& change, AssetEditing& editing,
                              AssetOperationReport& report) noexcept;
    // ReimportStatus: path를 다시 임포트할 원본이 있는지 본다(내용은 견주지 않는다 — 원본마다 상태
    // None·MissingSource·InvalidSource). 열려 있으면 메모리의 기록을, 아니면 파일의 기록을 본다.
    // 화면이 재임포트 앞에 불러 원본이 없으면 파일을 묻는다. path는 지금 경로다(옛 경로의 별칭을
    // 주면 열려 있어도 파일의 기록으로 답한다). 기록된 임포터가 없으면(out.importer가
    // UnsupportedSourceFormat) report.missingImporter에 까닭을 둔다. 오류: 열리지 않음
    // InvalidArgument,
    // 경로 규칙 InvalidPath, AssetService::OpenImportStatus·ImportStatus의 오류.
    //
    // 사용 예:
    //   AssetImportStatus status(allocator);
    //   if (session.ReimportStatus("/Game/Rock", status, report)) {
    //       for (const AssetImportSourceStatus& source : status.sources) {
    //           if (source.state != AssetDiagnosticCode::None) { /* 파일을 묻는다 */ }
    //       }
    //   }
    Result<void> ReimportStatus(StringView path, AssetImportStatus& out,
                                AssetOperationReport& report) noexcept;
    // ImportStatus: path의 임포트 기록 상태다(AssetService::ImportStatus 통과 — 잠금 없음,
    // 패키지를 열지 않는다). 오류: 열리지 않음 InvalidArgument, 서비스의 오류(진단은
    // report.diagnostic — 기록 없음은 InvalidArgument·진단 None).
    Result<void> ImportStatus(StringView path, AssetImportStatus& out,
                              AssetOperationReport& report) noexcept;

    // status(ReimportStatus의 결과)의 임포터가 사용자가 고른 파일 하나를 새 원본으로 받을 수
    // 있는지다. 확장자를 하나도 알리지 않는 임포터(다른 도구가 쓴 파일 묶음을 읽는다)와 등록되지
    // 않은 임포터면 거짓이다. 화면이 새 파일을 묻기 전에 본다.
    //
    // 사용 예:
    //   if (session.ReimportStatus(path, status, report) && session.CanPickSource(status)) {
    //       /* 파일을 묻는다 */
    //   }
    bool CanPickSource(const AssetImportStatus& status) const noexcept;

    // SetPlugins: 없는 임포터와 모르는 타입이 어느 플러그인의 것인지 찾을 재료다
    // (Docs/Design/BuildTargets 3.15절 BD64·BD69). 주지 않으면 report.missingImporter는 임포터
    // 이름만 알고 FindPluginType은 늘 비어 있다. 둘은 세션을 쓰는 동안 산다. 플러그인 파일은 처음
    // 찾을 때 한 번 읽는다.
    //
    // 사용 예(셸): assets.Session().SetPlugins(shellPlugins.Set(), *args.modules);
    void SetPlugins(const ProjectPluginSet& plugins, const ModuleLoader& modules) noexcept;

    // 등록되지 않은 type을 가진 플러그인이다. 어느 플러그인의 것도 아니거나 SetPlugins 전이면 빈
    // 값이다. 문자열은 SetPlugins를 다시 부르거나 세션이 사라질 때까지 유효하다.
    //
    // 사용 예:
    //   if (const auto owner = session.FindPluginType(entry.type); owner.HasValue()) {
    //       tip = MissingPluginText(subject, *owner, session.ProjectFile());
    //   }
    Optional<PluginTypeOwner> FindPluginType(const TypeId& type) noexcept;

    // 플러그인을 켜고 끄는 프로젝트 기술자의 경로다. SetPlugins 전이면 비어 있다.
    StringView ProjectFile() const noexcept;

    // 되돌리기 기록부다(22.5절 ST8a5a — 조작 넷이 성공하면 단계를 남긴다, report.recorded).
    const AssetOperationHistory& History() const noexcept {
        return history_;
    }

    // 조작 묶음을 연다(AssetOperationGroup 설명 — 열린 동안의 단계가 기록 하나로 모인다). 오류:
    // 열리지 않음 InvalidArgument.
    Result<AssetOperationGroup> BeginGroup() noexcept;

    // 열린 묶음 대기 기록의 마지막 단계를 되돌리고(Undo의 단계 하나와 같다 — Normal) 기록에서
    // 뺀다. Asset Browser Replace가 새 임포트에 실패하면 지운 옛 에셋을 휴지통에서 되살린다(23장
    // STD53 — 옛 에셋만 사라지지 않게). peers는 같은 동작에서 함께 지우는 에셋 id다(참조자가 모두
    // peers면 휴지통 삭제가 Force로 오른다 — Undo의 peers와 같다, AdvancedCopy 롤백). 되돌리기가
    // 실패하면 단계는 대기 기록에 남는다(묶음이 끝나면 기록된다). 오류: 열리지 않음
    // InvalidArgument, 묶음이 없음 NotReady, 대기 단계가 없음 NotFound, 단계 되돌리기의 오류(Undo와
    // 같다 — report.staleRecord 포함).
    Result<void> RevertGroupStep(AssetOperationReport& report,
                                 Span<const AssetId> peers = {}) noexcept;

    // 열린 묶음 수다(0이면 단계마다 기록 하나다).
    uint32 GroupDepth() const noexcept {
        return groupDepth_;
    }

    // undo 대상 기록(History 대상 규칙)의 적용된 단계를 뒤에서부터 하나씩 되돌린다(새 단계를 남기지
    // 않는다): 이동은 되돌아오는 Move, 복제는 사본을 mode로 휴지통 삭제(force는 mode가 줄 때만 —
    // 그 사이 참조됐거나 열린 dirty면 실패, peers는 같은 기록의 복제 단계 id), 삭제는 휴지통에서
    // 되살리기(AssetService::Restore). 단계가 실패하면 멈추고 기록은 그 자리에 남는다(다시 하면
    // 남은 단계부터). 영구 실패 — 단계 전에 손댈 경로의 id가 단계 id와 다름(StaleHandle) 또는
    // 되살릴 휴지통 파일이 없음(NotFound), 둘 다 report.staleRecord — 는 그 단계만 기록에서 뺀다
    // (report.droppedStep — 다른 단계와 그 휴지통 파일은 남는다, 단계가 남지 않으면 기록을 버린다
    // report.droppedRecord). 모두 되돌리면 기록을 redo 목록으로 옮긴다. 휴지통 파일 없이 끝난 복제
    // 단계(이미 디스크에 없던 사본)는 다시 할 수 없어 기록에서 뺀다(Warning). report.path는
    // 마지막으로 다룬 단계의 에셋이 지금 있는 경로다(실패하면 실패한 단계가 손댄 경로). 되돌린 복제
    // 단계의 휴지통 경로는 기록이 가져간다(report.trashFile은 빈다). 오류: 할 것이 없음 NotFound,
    // 열리지 않음 InvalidArgument, 묶음이 열림 NotReady, 반대 목록 자리 할당 실패,
    // Move·Delete·Restore의 오류.
    Result<void> Undo(AssetOperationReport& report,
                      AssetDeleteMode mode = AssetDeleteMode::Normal) noexcept;
    // redo 대상 기록의 남은 단계를 앞에서부터 다시 한다: 이동은 Move, 복제는 휴지통의 사본을
    // 되살림, 삭제는 mode로 휴지통 삭제(새 휴지통 파일 — peers는 같은 기록의 삭제 단계 id). 휴지통
    // 파일 없이 끝난 삭제 단계는 되돌릴 수 없어 기록에서 뺀다. 나머지 규칙·오류는 Undo와 같다.
    Result<void> Redo(AssetOperationReport& report,
                      AssetDeleteMode mode = AssetDeleteMode::Normal) noexcept;

    // 감시를 멈추고 서비스(집합)를 닫고 이 실행 휴지통을 지운다(되돌릴 수 없게 된다). 열리지
    // 않았으면 아무것도 하지 않는다. 열린 쓰기 구간이 있으면 Error를 남기고 잠금을 놓는다.
    void Close() noexcept;

private:
    friend class AssetWriteScope;
    friend class AssetOperationGroup;

    // 마운트 하나의 감시다(원천 주소가 바뀌지 않게 하나씩 할당한다).
    struct ContentWatch {
        // 설정이 원천을 주지 않은 마운트가 쓴다.
        PlatformAssetChangeSource platformSource;
        AssetChangeSource* source = nullptr;
        UniquePtr<AssetIndexWatch> watch;
        // 마지막 Pump 오류다(같은 오류를 되풀이해 알리지 않는다).
        ErrorCode pumpError = ErrorCode::None;
    };

    // 소유자 하나의 실행 휴지통이다.
    struct TrashRun {
        explicit TrashRun(Allocator& allocator) noexcept : directory(allocator) {
        }

        String directory;
        platform::FileLock lock;
    };

    // generation은 구간을 연 세션 세대다(Close 뒤 다시 연 세션의 깊이를 옛 구간이 줄이지 않게).
    void EndWrite(uint64 generation) noexcept;
    TrashRun& TrashOf(AssetMountOwner owner) noexcept {
        return owner == AssetMountOwner::Engine ? engineTrash_ : projectTrash_;
    }
    const TrashRun& TrashOf(AssetMountOwner owner) const noexcept {
        return owner == AssetMountOwner::Engine ? engineTrash_ : projectTrash_;
    }
    // 배치의 마운트마다 ContentWatch 자리를 만든다.
    Result<void> PrepareWatches(Span<AssetChangeSource* const> sources) noexcept;
    void PumpWatches() noexcept;
    // 쓰기 잠금을 쥔 채 색인 캐시를 쓴다(마지막으로 쓴 revision과 같으면 건너뛴다).
    void FlushCache() noexcept;
    Result<void> PrepareTrash(AssetMountOwner owner) noexcept;
    Result<void> MakeTrashRun(AssetMountOwner owner, StringView root) noexcept;
    void RemoveTrash(AssetMountOwner owner) noexcept;
    Result<void> StartWatches() noexcept;
    // path(정규화한 텍스트)의 열린 패키지를 삭제 전에 닫는다(열려 있지 않으면 아무것도 안 한다).
    // closedAll은 닫은 것이 저장하지 않은 새 패키지·missing이라 서비스 삭제가 필요 없음이다.
    Result<void> CloseForDelete(const LogicalPath& path, AssetDeleteMode mode,
                                AssetOperationReport& report, bool& closedAll) noexcept;
    // 복제 후보 candidate가 비어 있는지다(색인·별칭·집합·디스크).
    Result<bool> IsPathFree(const LogicalPath& candidate) noexcept;
    // 조작 넷의 본체다(기록하지 않는다 — 공개 조작 = Core + Record, 되돌리기는 Core만 부른다).
    Result<void> MoveCore(StringView source, StringView target, Span<const AssetMovePeer> peers,
                          AssetOperationReport& report) noexcept;
    // record의 이동 단계를 되돌릴 때(undo — 적용된 단계) 또는 다시 할 때(남은 단계) 서로의 peers를
    // out에 붙인다. 같은 에셋이 두 번 나오면 마지막 것이 끝 위치다.
    Result<void> CollectReplayPeers(const AssetOperationRecord& record, bool undo,
                                    Array<AssetMovePeer>& out) noexcept;
    Result<void> DeleteCore(StringView path, AssetDeleteMode mode, AssetOperationReport& report,
                            Span<const AssetId> peers) noexcept;
    // targetDirectory가 비면 source의 디렉터리다(Duplicate).
    Result<void> CopyCore(StringView source, StringView targetDirectory,
                          AssetOperationReport& report) noexcept;
    // 연 쓰기 구간(lock) 안에서 from을 directory의 name으로 복제한다. 이름 규칙은 choice다. 이
    // 호출이 연 원본은 끝에서 닫는다.
    Result<void> CopyLocked(const AssetDatabaseLock& lock, const LogicalPath& from,
                            StringView directory, StringView name, AssetNameChoice choice,
                            AssetOperationReport& report) noexcept;
    // 복제한 사본(report.path·id)을 열어 init으로 채우고 저장한 뒤 닫는다(CreateAssetFrom).
    Result<void> FillCopy(const AssetDatabaseLock& lock, const AssetCreateInitializer& init,
                          AssetOperationReport& report) noexcept;
    // 폴더 지우기 단계의 본체(열린 패키지 검사 + 색인 RemoveFolder)와 그 되돌리기(색인 AddFolder —
    // 그 자리가 이미 디렉터리면 성공, 파일이면 Warning과 AlreadyExists)다. 둘 다 스스로 쓰기 구간을
    // 연다(묶음 되돌리기도 부른다). replay(다시 하기)면 기록 없음 NotFound를 성공으로 본다(Info —
    // 36장 36.3절 11). report.path는 그 폴더 경로다.
    Result<void> RemoveFolderStep(StringView path, bool replay,
                                  AssetOperationReport& report) noexcept;
    Result<void> RestoreFolderStep(StringView path, AssetOperationReport& report) noexcept;
    // 휴지통 파일을 path로 되살린다(되돌리기 — 쓰기 구간 안 AssetService::Restore).
    Result<void> RestoreCore(StringView trashFile, StringView path,
                             AssetOperationReport& report) noexcept;
    // 디스크 참조자가 모두 peers인지 보고 그러면 mode에 Force를 더한다(그 밖에는 mode 그대로).
    Result<AssetDeleteMode> ResolvePeers(const LogicalPath& target, AssetDeleteMode mode,
                                         Span<const AssetId> peers) noexcept;
    // 성공한 조작의 단계를 남긴다(묶음 안이면 대기 기록에, 아니면 단계 하나짜리 기록을 기록부에).
    // before는 원래 경로 텍스트(여기서 정규화한다)이고 after·id·휴지통 파일은 report에서 읽는다.
    // force는 삭제가 Force로 지워졌는지다(단계에 남긴다). 실패는 Warning이다(조작은 성공 그대로).
    void Record(AssetOperationKind kind, StringView before, bool force,
                AssetOperationReport& report) noexcept;
    // 임포트가 만든 패키지들(report.imported·importedIds)의 Import 단계를 기록 하나로 남긴다
    // (source는 원본 OS 경로 — 표시용 before). 실패는 Warning이다.
    void RecordImport(StringView source, Span<const AssetId> ids,
                      AssetOperationReport& report) noexcept;
    // 번역기·확장자로 임포터를 고른다. importer는 고른 이름(strings가 쥘 수 있다),
    // sources·options는 번역 결과(비면 원본 그대로·옵션 없음)다. 고르지 못하면 importer가 빈 채
    // 성공한다.
    Result<void> ChooseImporter(StringView sourceFile, AssetImportTranslation& translation,
                                StringView& importer) noexcept;
    // Reimport가 닫기 전에 색인 요약·원본으로 서비스가 거부할 재임포트를 먼저 본다(23장 STD51
    // 개정 5 — 거부될 재임포트 때문에 편집을 버리지 않는다). 거부면 서비스와 같은 진단이다.
    Result<void> CheckReimportable(const AssetIndexEntry& main, StringView newSource,
                                   AssetOperationReport& report) noexcept;
    // 임포트 undo가 미리 닫기 전에 적용된 Import 단계마다 삭제가 거부될 조건(휴지통 준비·자리,
    // peers 밖 디스크·열린 참조자)을 먼저 본다(23장 STD51 개정 5). 거부면 그 단계 경로와 진단이다.
    Result<void> CheckImportUndo(const AssetOperationRecord& record, AssetDeleteMode mode,
                                 Span<const AssetId> peers, AssetOperationReport& report) noexcept;
    // mount 휴지통의 id 자리가 비었는지 본다(차 있으면 AlreadyExists — 서비스가 거부할 삭제
    // 때문에 닫지 않게, 22.5절).
    Result<void> CheckTrashSlot(AssetMount mount, AssetId id,
                                AssetOperationReport& report) noexcept;
    // 주 출력 owner의 재임포트가 닫을 후보를 ids에 모은다(주 출력, 그 기록의 출력, 같은 owner의
    // 참조 기록 항목, 주 출력을 EditorOnly로 참조하는 dirty 패키지). 오류: 할당 실패.
    Result<void> CollectReimportPackages(AssetId owner, Array<AssetId>& ids) noexcept;
    // ids 밖의 열린 패키지가 ids 가운데 하나를 가리키는지다. 가리키면 target에 가리킨 것,
    // referencer에 가리키는 것을 둔다. 오류: 할당 실패.
    Result<bool> FindOutsideReferencer(Span<const AssetId> ids, AssetId& target,
                                       AssetId& referencer) noexcept;
    // ids 중 열린 패키지를 모두 닫는다(재임포트 전·임포트 undo 전 — 23장 STD51). 하나라도
    // dirty인데 discardChanges가 아니면 아무것도 닫지 않고 Busy와 report.unsavedEdits·id·path다.
    // ids 밖의 열린 패키지가 가리켜도 아무것도 닫지 않고 Busy와 진단 ReferencedBy다. ids끼리의
    // 참조는 가리키는 쪽부터 닫는다. closer가 있으면 그것으로 닫는다.
    Result<void> ClosePackages(Span<const AssetId> ids, bool discardChanges,
                               AssetOperationReport& report) noexcept;
    // ids에서 다음에 닫을 열린 패키지다: 열린 패키지가 가리키지 않는 첫 번째. 서로 가리켜 그런 것이
    // 없으면 열린 첫 번째이고(닫기가 거부한다), 열린 것이 없으면 null이다.
    Result<AssetId> NextToClose(Span<const AssetId> ids) noexcept;
    // 묶음 하나를 닫는다(가장 바깥이면 대기 기록을 기록부에 넣는다). 옛 세대 묶음은 무시한다.
    void EndGroup(uint64 generation) noexcept;
    // 되돌리기·다시 하기 단계 하나다(undo는 역연산, redo는 재연산). peers는 휴지통 삭제에, moves는
    // 이동에 넘긴다.
    Result<void> UndoStep(AssetOperationStep& step, AssetDeleteMode mode, Span<const AssetId> peers,
                          Span<const AssetMovePeer> moves, AssetOperationReport& report) noexcept;
    Result<void> RedoStep(AssetOperationStep& step, AssetDeleteMode mode, Span<const AssetId> peers,
                          Span<const AssetMovePeer> moves, AssetOperationReport& report) noexcept;
    // 휴지통 파일이 있는지 먼저 보고(없으면 report.staleRecord와 NotFound — 영구 실패)
    // RestoreCore를 부른다.
    Result<void> RestoreStep(StringView trashFile, StringView path,
                             AssetOperationReport& report) noexcept;
    // 실패한 되돌리기·다시 하기 단계(record.steps[index])를 마무리한다: 보고 경로를 채우고, 영구
    // 실패면 그 단계만 기록에서 뺀다(비면 기록을 버리고, 끝까지 됐으면 반대 목록으로 옮긴다 —
    // inOpposite는 기록이 반대 목록의 중간 실패 기록인지다).
    void FinishFailedReplay(AssetOperationRecord& record, usize index, const Result<void>& failed,
                            bool undo, bool inOpposite, AssetOperationReport& report) noexcept;
    // path의 에셋 id(색인 또는 집합 경로 표)가 expected와 같은지 본다(expected가 null이면 보지
    // 않는다). 다르면 report를 비우고 path·staleRecord를 담아 StaleHandle이다.
    Result<void> CheckStepId(StringView path, AssetId expected,
                             AssetOperationReport& report) noexcept;

    // id 에셋의 기록된 임포터가 없으면 까닭을 report.missingImporter에 둔다(기록을 읽지 못하면
    // 그대로다). 재임포트가 UnsupportedSourceFormat으로 거부된 뒤 부른다.
    void DescribeRefusedImporter(StringView path, AssetId id,
                                 AssetOperationReport& report) noexcept;
    // status의 임포터가 없으면 까닭을 report.missingImporter에 둔다. 플러그인을 찾지 못하면(할당
    // 실패 포함) 임포터 이름만 둔다.
    void DescribeMissingImporter(const AssetImportStatus& status,
                                 AssetOperationReport& report) noexcept;

    Allocator* allocator_;
    ProjectLayout layout_;
    UniquePtr<AssetService> service_;
    platform::FileSystem* files_ = nullptr;
    SystemAssetClock systemClock_;
    AssetClock* clock_ = nullptr;
    // 마운트 번호 순서다(없는 마운트의 자리는 감시가 비어 있다).
    Array<UniquePtr<ContentWatch>> watches_;
    TrashRun projectTrash_;
    TrashRun engineTrash_;
    PackageReadOptions read_;
    AssetDatabaseLock lock_;
    AssetPackageCloser* closer_ = nullptr;
    AssetEditing* reimportEditing_ = nullptr;
    // 설정의 타입 Registry다(새 레벨 본문 인코딩 — CreateLevel).
    TypeRegistry* types_ = nullptr;
    NamePool* names_ = nullptr;
    // 새 레벨의 WorldSettings 클래스다(EditorAssetSessionConfig::worldSettingsType).
    TypeId worldSettingsType_{};
    AssetImporterTable* importers_ = nullptr;
    AssetImportTranslator translator_{};
    // 없는 임포터의 플러그인을 찾는 재료다(SetPlugins).
    const ProjectPluginSet* plugins_ = nullptr;
    const ModuleLoader* modules_ = nullptr;
    PluginTypeOwners pluginTypes_;
    bool pluginTypesRead_ = false;
    AssetOperationHistory history_;
    // 열린 묶음의 단계를 모으는 대기 기록이다(가장 바깥 묶음이 끝날 때 기록부에 들어간다).
    AssetOperationRecord pending_;
    uint32 groupDepth_ = 0;
    uint32 writeDepth_ = 0;
    // 열기마다 오르는 세대다(쓰기 구간이 쥔다).
    uint64 generation_ = 0;
    // 마지막으로 색인 캐시를 쓴 revision이다(아직 안 썼으면 NoFlushedRevision).
    static constexpr uint64 NoFlushedRevision = NumericLimits<uint64>::Max();
    uint64 flushedRevision_ = NoFlushedRevision;
    bool open_ = false;
};

} // namespace rocks::editor
