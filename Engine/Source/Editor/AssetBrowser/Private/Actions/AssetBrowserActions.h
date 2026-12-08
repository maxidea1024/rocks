#pragma once

#include "AssetBrowserActionKind.h"
#include "AssetBrowserActionResult.h"
#include "AssetBrowserPrompter.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/AssetOperationGroup.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetBrowserModel;
struct AssetOperationRecord;
class EditorAssetSession;

// 삭제 확인 대화상자가 보이는 참조자 경로 수 상한이다(넘으면 "외 N개" — 22.5절 ST8a5b 4).
inline constexpr usize AssetBrowserReferencerListLimit = 20;

// Asset Browser 조작 흐름이다(Docs/Design/RocksStrata 22.5절 ST8a5b 1 — 창 없는 클래스,
// EditorTests가 시험한다): 세션 조작(이름 바꾸기·복제·삭제·되돌리기)을 부르고, 물음과 실패 알림은
// AssetBrowserPrompter로 넘긴다. 여러 항목은 세션 묶음 하나 안에서 하나씩 하고 실패하면 거기서
// 멈춘다(앞의 것은 남고 되돌리기 기록은 하나). 한 번에 동작 하나다(진행 중이면 Busy).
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
    // paths(에셋)를 지운다(22.5절 ST8a5b 4): 열린 dirty가 있으면 편집 버리기를 한 번 묻고, 고른 것
    // 밖 참조자 목록과 함께 삭제를 확인한 뒤, 참조자 먼저 순서로 하나씩 세션 Delete(peers = 고른
    // id)를 부른다. 오류는 Rename과 같다.
    Result<void> Delete(Span<const StringView> paths, DoneCallback&& onDone) noexcept;
    // paths(에셋·폴더 카드 논리 경로)를 targetFolder 안으로 옮길 수 있는지다(22.5절 ST8a5c 2 — 끌기
    // 놓을 곳 판정): 대상이 모르는 폴더(All 포함)·다른 마운트이거나, 항목이 마운트 뿌리·대상 자신·
    // 대상의 조상(폴더)·이미 대상 안이면 거짓이다. 비교는 비교 키다.
    static bool CanMoveTo(const AssetBrowserModel& model, Span<const StringView> paths,
                          uint32 targetFolder) noexcept;
    // paths를 targetFolder(논리 경로) 안 같은 이름으로 하나씩 옮긴다(22.5절 ST8a5c 3 — 묶음 하나,
    // 실패하면 멈춤). 결과 select는 옮긴 경로들이다. 오류는 Rename과 같다.
    Result<void> MoveTo(Span<const StringView> paths, StringView targetFolder,
                        DoneCallback&& onDone) noexcept;
    // 세션 Undo·Redo다(삭제 단계가 열린 dirty로 멈추면 편집 버리기를 묻고 다시 한다). 결과 select는
    // 되돌린 뒤 있는 경로다(undo: 이동 before·삭제 before, redo: 이동·복제 after). 할 것이 없으면
    // 조용히 끝난다(changed 거짓). 오류는 Rename과 같다.
    Result<void> Undo(DoneCallback&& onDone) noexcept;
    Result<void> Redo(DoneCallback&& onDone) noexcept;

private:
    // 수명 표지다(prompter 콜백이 약하게 쥔다).
    struct LifetimeToken {};

    Result<void> Begin(AssetBrowserActionKind action, DoneCallback&& onDone) noexcept;
    void Finish() noexcept;
    // report_와 path로 실패를 알리고 끝낸다.
    void Fail(ErrorCode error, StringView path) noexcept;
    Result<void> AddSelect(StringView path) noexcept;
    Result<void> CopyPaths(Span<const StringView> paths) noexcept;
    // 지울 대상의 id·열린 dirty 수·고른 것 밖 참조자를 모으고 참조자 먼저 순서로 줄 세운다.
    Result<usize> PrepareDelete() noexcept;
    void AskDelete() noexcept;
    void RunDelete() noexcept;
    Result<void> CollectReplaySelect(bool undo) noexcept;
    void RunReplay() noexcept;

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
    AssetBrowserActionKind action_ = AssetBrowserActionKind::Rename;
    AssetDeleteMode mode_ = AssetDeleteMode::Normal;
    // 지울 것에 /Engine 에셋이 있는지다(삭제는 Force만 — 22.5절 ST8a5b 4).
    bool engine_ = false;
    usize next_ = 0;
    bool busy_ = false;
};

} // namespace rocks::editor
