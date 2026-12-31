#pragma once

#include "AssetAdvancedCopyPlan.h"
#include "AssetBrowserActionKind.h"
#include "AssetBrowserActionResult.h"
#include "AssetBrowserImportItem.h"
#include "AssetBrowserImportOptionsMemory.h"
#include "AssetBrowserPrompter.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationGroup.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorImportChoice.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetImporterTable;
class LogicalPath;

} // namespace rocks

namespace rocks::editor {

class AssetBrowserModel;
struct AssetOperationRecord;
class EditorAssetSession;
class ImportProgress;

// 삭제 확인 대화상자가 보이는 참조자 경로 수 상한이다(넘으면 "외 N개" — 22.5절 ST8a5b 4).
inline constexpr usize AssetBrowserReferencerListLimit = 20;
// 임포트 이름 정리 접두다(23장 STD52 — 정리한 첫 문자가 글자·숫자가 아니거나 예약 이름이면 앞에
// 붙인다).
inline constexpr StringView AssetBrowserImportNamePrefix = "Asset";
// "New Folder" 임시 항목의 기본 이름이다(33.12절 4·36장 STD183 — UE SContentBrowser "NewFolder",
// 차 있으면 NewFolder1…).
inline constexpr StringView AssetBrowserNewFolderName = "NewFolder";

// Asset Browser 조작 흐름이다(Docs/Design/RocksStrata 22.5절 ST8a5b 1 — 창 없는 클래스,
// EditorTests가 시험한다): 세션 조작(이름 바꾸기·복제·삭제·되돌리기·임포트)을 부르고, 물음과 실패
// 알림은 AssetBrowserPrompter로 넘긴다. 여러 항목은 세션 묶음 하나 안에서 하나씩 하고 실패하면
// 거기서 멈춘다(앞의 것은 남고 되돌리기 기록은 하나). 임포트·재임포트만 실패한 파일을 목록에 모으고
// 다음 파일로 간다(23장 23.4절 — 서로 독립한 파일). 한 번에 동작 하나다(진행 중이면 Busy).
//
// 사용 예(화면):
//   StringView paths[] = {"/Game/Rock", "/Game/Tree"};
//   (void)actions.Delete(paths, AssetBrowserActions::DoneCallback::CreateRaw(this, &View::OnDone));
//   // OnDone(result): result.changed면 모델을 다시 만들고 result.select를 고른다.
//
// 수명: session·prompter는 이 객체보다 오래 산다. prompter에 넘긴 콜백은 이 객체의 수명 표지로
// 감싸 이 객체가 사라진 뒤 답해도 아무것도 하지 않는다. onDone은 동작이 끝날 때 한 번 부른다(취소·
// 실패 포함 — 콜백 안에서 새 동작을 시작해도 된다). UI 스레드 전용이다.
class AssetBrowserActions {
public:
    using DoneCallback = Delegate<void(const AssetBrowserActionResult&)>;

    AssetBrowserActions(Allocator& allocator, EditorAssetSession& session,
                        AssetBrowserPrompter& prompter) noexcept;
    AssetBrowserActions(const AssetBrowserActions&) = delete;
    AssetBrowserActions& operator=(const AssetBrowserActions&) = delete;
    ~AssetBrowserActions() noexcept;

    // 동작이 진행 중인지다(물음을 기다리는 중 포함).
    bool IsBusy() const noexcept {
        return busy_;
    }

    // 이름 바꾸기 입력 검사다(22.5절 ST8a5b 2): 비지 않음, '/' 없음, 부모 경로 + 이름이 논리 경로
    // 규칙을 통과, 같은 폴더에 비교 키가 같은 폴더·에셋 없음(자기 자신 — 대소문자만 바꾸기 — 은
    // 허용). 실패하면 error에 현지화 문구를 담고 거짓이다. path는 바꿀 항목의 논리 경로다.
    static bool ValidateName(Allocator& allocator, const AssetBrowserModel& model, StringView path,
                             StringView name, Text& error) noexcept;
    // 새 이름 검사다(38장 세부 5 — 경로 선택기 이름 방식): ValidateName과 같은 규칙·문구이고 자기
    // 자신 허용만 없다. folder는 넣을 폴더의 논리 경로다.
    static bool ValidateNewName(Allocator& allocator, const AssetBrowserModel& model,
                                StringView folder, StringView name, Text& error) noexcept;
    // 실패를 오류 대화상자 갈래로 나눈다(22.5절 ST8a5b 6).
    static AssetBrowserFailureKind Classify(AssetBrowserActionKind action, ErrorCode error,
                                            const AssetOperationReport& report) noexcept;
    // 빈 자리 문맥 메뉴의 되돌리기 문구다(22.5절 ST8a5b 5): 단계 하나면 "Undo Rename 'Rock'"(같은
    // 부모 폴더 안 이동은 Rename, 아니면 Move·Duplicate·Delete — 이름은 단계 before의 마지막
    // 마디), 여럿이면 "Undo Delete 3 Items", record가 null이면 "Undo"다. undo가 거짓이면 Redo.
    static Text HistoryLabel(Allocator& allocator, const AssetOperationRecord* record,
                             bool undo) noexcept;

    // path를 같은 폴더 안 newName으로 바꾼다. 결과 select는 새 경로다. 오류(동작을 시작하지
    // 못함): 진행 중 Busy, 할당 실패. 조작 실패는 prompter로 알리고 onDone을 부른다.
    Result<void> Rename(StringView path, StringView newName, DoneCallback&& onDone) noexcept;
    // paths(에셋)를 하나씩 복제한다. 결과 select는 사본들이고, 하나면 renameFirst다. 오류는
    // Rename과 같다.
    Result<void> Duplicate(Span<const StringView> paths, DoneCallback&& onDone) noexcept;
    // 빈 폴더 path(쓸 수 있는 콘텐츠 아래 논리 경로 — 이름은 New Folder 임시 항목에서 사람이 지은
    // 것)를 만든다(Docs/Design/RocksStrata 36장 STD183 — 세션 AddFolder). 결과 select는 만든 폴더다
    // (이름 편집은 이미 끝났다 — renameFirst 거짓, 되돌리기 기록 없음 — UE와 같다). 오류는
    // Rename과 같다 — 쓸 수 있는 콘텐츠 밖·마운트 뿌리는 InvalidArgument, 같은 이름이 있으면
    // AlreadyExists 실패 알림이다.
    Result<void> CreateFolder(StringView path, DoneCallback&& onDone) noexcept;
    // paths(에셋)를 지운다(22.5절 ST8a5b 4): 열린 dirty가 있으면 편집 버리기를 한 번 묻고, 고른 것
    // 밖 참조자 목록과 함께 삭제를 확인한 뒤, 참조자 먼저 순서로 하나씩 세션 Delete(peers = 고른
    // id)를 부른다. 오류는 Rename과 같다.
    Result<void> Delete(Span<const StringView> paths, DoneCallback&& onDone) noexcept;
    // folders(쓸 수 있는 콘텐츠 아래 논리 폴더 — 마운트 뿌리 아님)를 그 안 에셋·하위 폴더와 함께
    // 지운다 (Docs/Design/RocksStrata 36장 36.3절 12 — UE AssetViewUtils::DeleteFolders). 다른
    // 대상의 자손인 대상은 뺀다. 안에 에셋이 있으면 ConfirmDeleteFolders로 묻고, 이어 Delete와 같은
    // 물음(편집 버리기·삭제 확인)을 거쳐 묶음 하나 안에서 에셋을 지운 뒤 폴더를 깊은 것부터 세션
    // RemoveFolder로 지운다. 에셋이 없으면 묻지 않는다. 에셋 지우기가 실패하면 폴더는 그대로다.
    // 패키지가 아닌 파일이나 저장하지 않은 새 에셋이 남은 폴더(와 그 조상)는 남기고 Warning이다.
    // 결과 select는 비어 있다(본체 Rebuild가 남은 가장 가까운 조상으로 간다).
    //
    // 사용 예:
    //   StringView folders[] = {"/Game/Props"};
    //   (void)actions.DeleteFolders(folders, DoneCallback::CreateRaw(this, &View::OnDone));
    //
    // 오류는 Rename과 같다. 대상이 비었거나 쓸 수 있는 콘텐츠 밖·마운트 뿌리면 실패
    // 알림(InvalidArgument), 색인 폴더 기록에 없으면 실패 알림(NotFound)이다. folders는 부르는
    // 동안만 읽는다(경로는 복사한다).
    Result<void> DeleteFolders(Span<const StringView> folders, DoneCallback&& onDone) noexcept;
    // path(에셋·폴더 카드 논리 경로) 하나를 targetFolder 안으로 옮길 수 있는지다(36장 36.3절 21 —
    // UE CanMoveItem, 끌어 놓기는 항목마다 따로 본다): 대상이 모르는 폴더(All 포함)·임시 폴더·다른
    // 마운트이거나, 항목이 모르는 경로·마운트 뿌리·임시 항목·대상 자신·대상의 조상(폴더)·이미 대상
    // 안이면 거짓이다. 비교는 비교 키다.
    static bool CanMoveItem(const AssetBrowserModel& model, StringView path,
                            uint32 targetFolder) noexcept;
    // path 하나를 targetFolder 안으로 복사할 수 있는지다(36.3절 21 — UE CanCopyItem): 대상이
    // 쓸 수 있는 콘텐츠 아래 폴더여야 하고(임시 폴더 아님), 에셋은 지금 폴더로도 되며(고유 이름),
    // 폴더는 마운트 뿌리·대상 자신·대상의 조상·대상의 바로 아래(제 부모로 복사 — 36.6절 24)면
    // 거짓이다.
    static bool CanCopyItem(const AssetBrowserModel& model, StringView path,
                            uint32 targetFolder) noexcept;
    // paths를 targetFolder(논리 경로) 안 같은 이름으로 하나씩 옮긴다(22.5절 ST8a5c 3 — 묶음 하나,
    // 실패하면 멈춤). 마운트를 넘으면 고른 것끼리의 참조는 옮긴 뒤 위치로 보고, 실패하면 앞의
    // 이동도 되돌린다(AssetSystem 4.8절 7). 결과 select는 옮긴 경로들이다. 오류는 Rename과 같다.
    Result<void> MoveTo(Span<const StringView> paths, StringView targetFolder,
                        DoneCallback&& onDone) noexcept;
    // paths(에셋·폴더 논리 경로)를 targetFolder(쓸 수 있는 콘텐츠 아래 논리 폴더) 안으로 하나씩
    // 복사한다 (36장 36.3절 21 — 끌어 놓기 Copy Here, UE BulkCopyItems): 에셋은 세션 Copy(원래
    // 이름부터 첫 빈 이름, 새 id), 폴더는 `<대상>/<이름>` 아래 하위 폴더를 빈 것까지 만들고(있으면
    // 그 기록 철자 그대로 — 기록 없음) 에셋(색인 에셋과 그 아래 저장 안 한 새 패키지)마다 같은 상대
    // 디렉터리로 Copy한다. 참조는 고치지 않는다. 묶음 하나이고 실패하면 멈춘다(앞의 사본은 남고
    // 기록에 있다). 결과 select는 사본 에셋·복사한 폴더 뿌리다(뿌리는 정하자마자 — 중간 실패에도).
    //
    // 사용 예(끌어 놓기 메뉴):
    //   StringView paths[] = {"/Engine/Rocks/Granite", "/Game/Props"};
    //   (void)actions.CopyTo(paths, "/Game/Kit", DoneCallback::CreateRaw(this, &View::OnDone));
    //
    // 오류는 Rename과 같다. paths가 비었거나 targetFolder가 쓸 수 있는 콘텐츠 밖이면 실패 알림
    // (InvalidArgument), 폴더가 자기 자신·자기 아래·제 부모로 가면 실패 알림(InvalidArgument),
    // 색인 폴더 기록에 없으면 실패 알림(NotFound)이다.
    Result<void> CopyTo(Span<const StringView> paths, StringView targetFolder,
                        DoneCallback&& onDone) noexcept;
    // paths(에셋·폴더 논리 경로 — 끌어 놓기 Filter를 통과한 것)를 targetFolder(쓸 수 있는 콘텐츠
    // 아래 논리 폴더)로 Advanced Copy한다(36장 36.3절 23 — 끌어 놓기 Advanced Copy Here, UE
    // BeginAdvancedCopyPackages 뒤쪽 — 저장 물음은 부르는 쪽이 먼저 한다): 계획을 만들고(Generate
    // Dependencies 켬) prompter ReviewAdvancedCopy로 보고 대화상자를 연다(열린 동안 Busy). OK면 켠
    // 행의 대상을 풀고(AssetAdvancedCopyPlan::ResolveRequests — 빈 이름·앞 행 대상 예약) 세션
    // AdvancedCopy를 한 번 부른다(기록 하나). 결과 select는 사본 경로들이고 changed가 참이다.
    // Cancel이면 아무것도 하지 않고 끝난다(changed 거짓).
    //
    // 사용 예(끌어 놓기 메뉴 — 저장 물음 뒤):
    //   StringView paths[] = {"/Game/Props/Rock"};
    //   (void)actions.AdvancedCopy(paths, "/Game/Kit", DoneCallback::CreateRaw(this,
    //   &View::OnDone));
    //
    // 오류(동작을 시작하지 못함)는 Rename과 같다. paths가 비었거나 targetFolder가 쓸 수 있는 콘텐츠
    // 밖이면 실패 알림(InvalidArgument), 계획을 만들지 못하면 실패 알림(첫 경로), 대상이 경로
    // 규칙을 어기면 실패 알림(그 대상 — InvalidPath 진단), 세션 AdvancedCopy 실패는 실패
    // 알림(실패한 원본 — 사본은 남지 않는다)이다.
    Result<void> AdvancedCopy(Span<const StringView> paths, StringView targetFolder,
                              DoneCallback&& onDone) noexcept;
    // 세션 Undo·Redo다(삭제 단계가 열린 dirty로 멈추면 편집 버리기를 묻고 다시 한다). 결과 select는
    // 되돌린 뒤 있는 경로다(undo: 이동 before·삭제 before, redo: 이동·복제 after). 할 것이 없으면
    // 조용히 끝난다(changed 거짓). 오류는 Rename과 같다.
    Result<void> Undo(DoneCallback&& onDone) noexcept;
    Result<void> Redo(DoneCallback&& onDone) noexcept;

    // files(절대 OS 경로)를 targetFolder(쓸 수 있는 콘텐츠 아래 논리 폴더) 안에
    // 임포트한다(23장 23.4절 세부 2–6): 처음에 파일마다 임포터·정리한 이름·같은 일괄 고유 이름을
    // 정하고(기본 임포터 없음 NoImporter, 이름을 만들 수 없음 InvalidName 줄), 세션 묶음 하나
    // 안에서 하나씩 임포트한다. 대상에 색인 에셋이 있으면 prompter ResolveImportConflict로
    // 묻고(applyToAll 답은 같은 갈래에만), 색인 밖 점유(별칭·디스크·새 패키지)면 묻지 않고 Keep
    // Both다(Info). 세션이 열린 dirty로 거부하면 편집 버리기를 한 번만 묻는다. 고를 것을 답하는
    // 임포터면(previewsOptions — VDB) 파일마다 먼저 prompter ChooseImportOptions로 묻고, 이어지는
    // 번호의 파일들을 시퀀스 하나로 가져가면 files에 함께 든 그 파일들은 따로 가져오지
    // 않는다(23.10절). 임포터가 "나머지에도 적용" 이름을 주면(글꼴) 그 답을 켠 뒤의 같은 임포터
    // 파일은 묻지 않는다. 답하지 않은 칸이 생기거나 고른 값이 후보에 없으면 다시 묻는다. 답은 이
    // 임포트가 끝나면 버린다(Docs/Design/Font 14.6절 2). 한 파일 실패는 줄로 모으고 다음 파일로
    // 가며, 끝에 줄이 있으면 ShowImportFailures 한 번이다. 결과 select는 성공한 주 출력들이다.
    //
    // 사용 예(끌어 놓기):
    //   StringView files[] = {"D:/Art/Rock.png", "D:/Art/Tree.png"};
    //   (void)actions.Import(files, "/Game/Props", DoneCallback::CreateRaw(this, &View::OnDone));
    //
    // 오류(동작을 시작하지 못함)는 Rename과 같다. targetFolder가 쓸 수 있는 콘텐츠 아래가 아니거나
    // 세션이 임포트를 못 하면(CanImport 거짓) 실패 알림(InvalidArgument)으로 끝난다.
    Result<void> Import(Span<const StringView> files, StringView targetFolder,
                        DoneCallback&& onDone) noexcept;
    // paths(소유 기록 에셋)를 기록 원본으로 하나씩 다시 임포트한다(23.4절 세부 7 — 기록 없음,
    // 편집 버리기 한 번, 실패 줄 모아 알림). 결과 select는 다시 임포트한 주 출력들이다. 오류는
    // Rename과 같다.
    Result<void> Reimport(Span<const StringView> paths, DoneCallback&& onDone) noexcept;
    // path를 file(절대 OS 경로 — 새 원본 전체)로 다시 임포트한다("Reimport with New File").
    // 나머지는 Reimport와 같다.
    Result<void> ReimportWithFile(StringView path, StringView file, DoneCallback&& onDone) noexcept;
    // path를 새 파일로 다시 임포트할 수 있는지다. 화면이 파일을 묻기 전에 부른다. 임포터가 없거나
    // 고른 파일 하나를 받지 못하면 실패 줄로 알리고 거짓이다(파일을 골라도 소용없다). 기록을 읽지
    // 못하면 참이다 — 재임포트가 까닭을 알린다. 오류는 Rename과 같다.
    Result<bool> CheckNewSource(StringView path) noexcept;
    // 임포트 기록이 없는 path에 file(절대 OS 경로)을 처음 넣는다("Import..." — 23.5절 7,
    // EditorAssetSession::CanImportInto가 참인 에셋). id와 사용자가 고친 설정은 남는다. 물음·실패
    // 목록·결과는 ReimportWithFile과 같고 문구만 임포트다. 되돌리기 기록은 없다.
    Result<void> ImportInto(StringView path, StringView file, DoneCallback&& onDone) noexcept;
    // paths(OS 경로) 가운데 확장자 기본 임포터가 있는 파일 수다(23.5절 세부 5 — OS 끌기 놓을 곳
    // 판정, STD54: 파일을 읽지 않고 번역기도 부르지 않는다). 확장자는 마지막 경로 성분의 마지막 점
    // 뒤(Path::Extension)이고 대소문자를 가리지 않는다. 확장자 없는 경로(디렉터리 이름 포함)는
    // 세지 않는다.
    //
    // 사용 예:
    //   const usize count = AssetBrowserActions::CountImportableFiles(*importers, files->Paths());
    static usize CountImportableFiles(const AssetImporterTable& importers,
                                      Span<const String> paths) noexcept;

private:
    // 수명 표지다(prompter 콜백이 약하게 쥔다).
    struct LifetimeToken {};

    Result<void> Begin(AssetBrowserActionKind action, DoneCallback&& onDone) noexcept;
    void Finish() noexcept;
    // report_와 path로 실패를 알리고 끝낸다.
    void Fail(ErrorCode error, StringView path) noexcept;
    Result<void> AddSelect(StringView path) noexcept;
    Result<void> CopyPaths(Span<const StringView> paths) noexcept;
    // Advanced Copy 보고 답이다(OK면 대상을 풀어 세션 AdvancedCopy).
    void AnswerAdvancedCopy(bool ok, StringView find, StringView replace) noexcept;
    // 지울 대상의 id·열린 dirty 수·고른 것 밖 참조자를 모으고 참조자 먼저 순서로 줄 세운다.
    Result<usize> PrepareDelete() noexcept;
    // paths_를 지울 순서로 준비하고 편집 버리기를 물은 뒤 AskDelete로 간다(Delete·DeleteFolders).
    void StartDelete() noexcept;
    void AskDelete() noexcept;
    void RunDelete() noexcept;
    // 폴더 대상을 모은다: 조상 대상만 targets에, 그 아래 에셋 경로는 paths_에, 폴더 기록 경로는
    // folders_에(깊은 것부터) 둔다. 오류: 경로 규칙·쓸 수 있는 콘텐츠 밖·마운트 뿌리
    // InvalidArgument, 할당 실패.
    Result<void> CollectFolderDelete(Span<const StringView> folders,
                                     Array<StringView>& targets) noexcept;
    // folders_를 차례로 세션 RemoveFolder로 지운다(남은 폴더의 조상은 건너뛴다).
    void RunFolderRemoval() noexcept;
    // CopyTo 한 항목이다(에셋이면 세션 Copy, 아니면 CopyFolder). 실패하면 failed에 실패한 경로를
    // 둔다(비면 path).
    Result<void> CopyItem(StringView path, StringView targetFolder, String& failed) noexcept;
    Result<void> CopyFolder(const LogicalPath& source, StringView targetFolder,
                            String& failed) noexcept;
    // path(논리 폴더)의 색인 폴더 기록(비교 키)이 있는지다. 있으면 spelled에 기록 철자를 둔다.
    Result<bool> FindFolderRecord(StringView path, String& spelled) noexcept;
    // 마운트를 넘어 targetFolder로 옮기는 에셋을 out에 모은다(MoveTo).
    Result<void> CollectMovePeers(Span<const StringView> paths, StringView targetFolder,
                                  Array<AssetMovePeer>& out) noexcept;
    // 마운트를 넘는 옮기기가 실패하면 기록된 앞의 이동 count개를 되돌린다(peers가 비면 하지
    // 않는다).
    void RevertCrossMountMoves(Span<const AssetMovePeer> peers, usize count) noexcept;
    Result<void> CollectReplaySelect(bool undo) noexcept;
    void RunReplay() noexcept;

    // 임포트 한 파일의 진행이다(다음 파일로 감·물음 답을 기다림·남은 파일 모두 건너뜀).
    enum class ImportStep : uint8 {
        Advance,
        Wait,
        Cancel
    };

    // file 하나의 계획 줄을 imports_에 더한다(못 하면 실패 줄 — 할당 실패만 오류). 앞 항목의
    // 시퀀스에 든 파일이면 임포터와 이름을 정하지 않고 covered로만 더한다.
    Result<void> PlanImport(StringView file) noexcept;
    // item의 임포터와 이어지는 파일을 정한다. 맡을 임포터가 없으면 NotFound다.
    Result<void> InspectImport(AssetBrowserImportItem& item) noexcept;
    // imports_[index](끝이면 새 항목)의 대상 경로를 importFolder_ 안에서 정한다(같은 일괄의 다른
    // 항목과 겹치지 않는 이름). 오류: 이름을 만들 수 없음 InvalidArgument, 할당 실패.
    Result<void> NameImport(const AssetBrowserImportItem& item, usize index, bool sequence,
                            String& target, String& key) noexcept;
    // from 뒤의 항목마다 앞 항목의 시퀀스에 드는지 다시 정한다(시퀀스 선택이 바뀐 뒤).
    void UpdateCovered(usize from) noexcept;
    bool IsCovered(StringView source, usize before) const noexcept;
    void RunImports() noexcept;
    // step대로 다음 파일로 가거나(Advance) 남은 파일을 모두 건너뛴다(Cancel — Info).
    void AdvanceImports(ImportStep step) noexcept;
    // progress는 지금 바퀴의 진행 창이다(원본을 읽는 동안 누른 Cancel을 본다).
    ImportStep StartImport(const ImportProgress& progress) noexcept;
    // from부터 따로 가져올 파일 수다(앞 항목의 시퀀스에 든 파일은 뺀다).
    usize ImportsFrom(usize from) const noexcept;
    // 임포트 창을 묻는다(물었으면 Wait, 원본을 읽지 못하면 실패 줄과 Advance). 앞 파일의 답을
    // 쓰기로 해 물을 것이 없으면 비어 있다(그대로 이어서 가져온다).
    Optional<ImportStep> AskImportOptions(const ImportProgress& progress) noexcept;
    // 지금 파일 뒤에 importer로 따로 가져올 파일이 있는지다.
    bool HasLaterImport(const AssetImporter& importer) const noexcept;
    void AnswerImportOptions(AssetBrowserImportOptionsAnswer answer) noexcept;
    // 지금 항목의 물음에 답했다. choice가 있으면 충돌 답이다. 바퀴를 다시 돌아 진행 창 안에서
    // 가져온다(23.9절 1).
    void ContinueImport(Optional<AssetBrowserImportChoice> choice) noexcept;
    // 지금 항목의 임포트 창에서 고른 값이다(창이 없었으면 기본값 — 세션이 고른다).
    Result<EditorImportChoice>
    ChosenImport(Array<reflection_text::TextAssignment>& options) const noexcept;
    // 이 일괄에서 지금 파일을 뺀 다른 파일들의 계획 경로 키를 out에 모은다(곧 쓸 이름이라 비워 둔다
    // — 23.4절 세부 3). 가리키는 글은 imports_의 것이다. 오류: 할당 실패.
    Result<void> CollectPlannedKeys(Array<StringView>& out) const noexcept;
    ImportStep ApplyImport(AssetBrowserImportChoice choice) noexcept;
    // 지금 파일을 target으로 임포트한다(성공하면 고르기·로그). 실패면 report_가 사유다.
    Result<void> ImportAt(StringView target) noexcept;
    // 세션 연산 실패를 다룬다: 열린 dirty 거부면 아직 묻지 않았을 때 버리기를 묻고(Wait — 예면
    // 임포트는 choice로, 재임포트는 같은 경로로 다시), 진행 창에서 취소했으면 Cancel, 아니면 실패
    // 줄이다(Advance).
    ImportStep HandleImportRefusal(ErrorCode error, StringView source,
                                   AssetBrowserImportChoice choice) noexcept;
    void AddImportFailure(StringView source, AssetBrowserImportFailureReason reason,
                          ErrorCode error, AssetDiagnosticCode diagnostic,
                          StringView detail = {}) noexcept;
    // report_의 진단으로 사유를 가른 실패 줄이다(Locked·Failed).
    void AddImportFailure(StringView source, ErrorCode error) noexcept;
    void LogImportWarnings(StringView source) noexcept;
    // 다른 열린 에셋이 써서 닫지 않고 재임포트했으면 저장할 것이 남았다고 적는다.
    void LogKeptOpen() const noexcept;
    void FinishImports() noexcept;
    void RunReimports() noexcept;
    // path 하나를 file로 읽는다(ReimportWithFile·ImportInto — action은 문구만 가른다).
    Result<void> ReadFileInto(AssetBrowserActionKind action, StringView path, StringView file,
                              DoneCallback&& onDone) noexcept;
    // 지금 경로 하나를 재임포트한다.
    ImportStep ReimportCurrent() noexcept;

    Allocator& allocator_;
    EditorAssetSession& session_;
    AssetBrowserPrompter& prompter_;
    SharedPtr<LifetimeToken> token_;
    AssetOperationReport report_;
    AssetBrowserActionResult result_;
    DoneCallback onDone_;
    AssetOperationGroup group_;
    Array<String> paths_;
    Array<AssetId> ids_;
    Array<String> referencers_;
    // 폴더 삭제가 지울 폴더 경로다(깊은 것부터 — 36.3절 12).
    Array<String> folders_;
    Array<AssetBrowserImportItem> imports_;
    // 임포트 대상 논리 폴더다.
    String importFolder_;
    // 지금 항목의 임포트 창 내용이다(답한 뒤 가져올 때까지 산다).
    Optional<AssetImportOptionPreview> importOptions_;
    // "나머지에도 적용"을 켠 답이다. 임포트 하나가 끝나면 비운다.
    AssetBrowserImportOptionsMemory importMemory_;
    // 지금 항목의 물음에 답했는지와, 충돌·편집 버리기 물음 뒤 할 일이다. 답한 항목은 바퀴 머리의
    // 취소 확인을 건너뛴다(23.9절 3).
    bool importAnswered_ = false;
    Optional<AssetBrowserImportChoice> importChoice_;
    Array<AssetBrowserImportFailure> importFailures_;
    // 재임포트의 새 원본이다(비면 기록 원본).
    String reimportFile_;
    // Advanced Copy 계획·입력 경로(paths_를 가리킨다)·대상 폴더다(보고 답까지 산다).
    AssetAdvancedCopyPlan advancedPlan_;
    Array<StringView> advancedPaths_;
    String advancedTarget_;
    // applyToAll로 기억한 답과 그 갈래(Overwrite 갈래인지)다.
    AssetBrowserImportChoice allChoice_ = AssetBrowserImportChoice::Skip;
    bool allSet_ = false;
    bool allOverwrite_ = false;
    // 이 동작에서 편집 버리기를 이미 물었는지다(답은 mode_ — 예면 DiscardChanges).
    bool discardAsked_ = false;
    // 물음을 기다리기 직전 진행 창 Cancel이 눌렸는지다(답한 항목 뒤 남은 항목을 건너뛴다 —
    // 23.9절 3).
    bool importCancelRequested_ = false;
    // 임포트·재임포트 바퀴가 도는 중인지와, 그동안 물음 콜백이 그 자리에서 답해 이어 돌 표시다
    // (23.9절 1 — 다시 들어가지 않는다).
    bool importRunning_ = false;
    bool importResumePending_ = false;
    // 이 동작에서 진행 작업 시작·계수 실패 Warning을 이미 냈는지다(23.9절 4 — 동작마다 한 번).
    bool importProgressWarned_ = false;
    AssetBrowserActionKind action_ = AssetBrowserActionKind::Rename;
    AssetDeleteMode mode_ = AssetDeleteMode::Normal;
    // 지울 것에 /Engine 에셋이 있는지다(삭제는 Force만 — 22.5절 ST8a5b 4).
    bool engine_ = false;
    usize next_ = 0;
    bool busy_ = false;
};

} // namespace rocks::editor
