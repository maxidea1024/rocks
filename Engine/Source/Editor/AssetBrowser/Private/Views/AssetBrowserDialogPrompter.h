#pragma once

#include "../Actions/AssetBrowserPrompter.h"

#include <Core/Memory/SharedPtr.h>
#include <ToolElements/Dialogs/CustomDialog.h>

namespace rocks::ui {

class CheckBox;
class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetAdvancedCopyReport;
class AssetImportOptionsView;

// Asset Browser 물음을 ToolElements 대화상자로 묻는다(Docs/Design/RocksStrata 22.5절 ST8a5b 1·4·6):
// 삭제 확인은 CustomDialog(개수 + 고른 것 밖 참조자 목록 + 경고, [Delete|Force Delete][Cancel]),
// 편집 버리기와 폴더 삭제 확인(36장 36.3절 12)은 MessageDialog(YesNo), 실패는 MessageDialog(Ok,
// Error 범주)다. 임포트 충돌은 CustomDialog([Overwrite|Replace][Keep Both][Skip][Cancel] + 남은
// 파일이 있으면 "Apply to all remaining" 체크), 임포트 실패 목록은 CustomDialog(Error 아이콘,
// [OK])다(23장 23.4절 세부 8). Advanced Copy 보고는 CustomDialog("Advanced Copy Asset Report",
// 800×600, 내용 AssetAdvancedCopyReport, [OK][Cancel] — 켠 행이 없으면 OK 꺼짐)다(36장 36.3절 23).
// 임포트 창은 CustomDialog(제목은 임포터, 내용 AssetImportOptionsView, [Import][Cancel] — 고른
// 데이터가 없으면 Import 꺼짐 + 같은 임포터의 파일이 뒤에 있고 임포터가 이름을 줬으면 "나머지에도
// 적용" 체크)다(23장 23.10절).
// 한 번에 대화상자 하나다(동작이 한 번에 하나라서 — 열린 채 또 물으면 Warning과 함께 앞 물음을
// Cancel로 닫는다). 대화상자를 열지 못하면(모달 서비스 없음 등) Warning을 남기고 Cancel·아니오로
// 답한다.
//
// 사용 예(본체):
//   auto prompter = SharedPtr<AssetBrowserDialogPrompter>::TryMake(allocator, allocator, shaper,
//                                                                  *this);
//   auto actions = SharedPtr<AssetBrowserActions>::TryMake(allocator, allocator, session,
//                                                          *prompter.Value());
//
// 수명: from(본체)은 이 객체보다 오래 산다. 소멸자가 열린 대화상자를 닫는다(답은 버린다 — 동작도
// 같이 사라진다). UI 스레드 전용이다.
class AssetBrowserDialogPrompter final : public AssetBrowserPrompter {
public:
    AssetBrowserDialogPrompter(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               const ui::Element& from) noexcept;
    AssetBrowserDialogPrompter(const AssetBrowserDialogPrompter&) = delete;
    AssetBrowserDialogPrompter& operator=(const AssetBrowserDialogPrompter&) = delete;
    ~AssetBrowserDialogPrompter() noexcept override;

    void ConfirmDelete(const AssetBrowserDeletePrompt& prompt,
                       DeleteCallback&& onAnswer) noexcept override;
    void ConfirmDiscard(usize dirtyCount, ConfirmCallback&& onAnswer) noexcept override;
    void ConfirmDeleteFolders(const AssetBrowserFolderDeletePrompt& prompt,
                              ConfirmCallback&& onAnswer) noexcept override;
    void ShowFailure(const AssetBrowserFailure& failure) noexcept override;
    void ResolveImportConflict(const AssetBrowserImportConflict& conflict,
                               ImportConflictCallback&& onAnswer) noexcept override;
    void ChooseImportOptions(const AssetBrowserImportOptionsQuestion& question,
                             ImportOptionsCallback&& onAnswer) noexcept override;
    void ShowImportFailures(const AssetBrowserImportFailureList& list) noexcept override;
    void ReviewAdvancedCopy(const AssetBrowserAdvancedCopyReview& review,
                            AdvancedCopyCallback&& onAnswer) noexcept override;

    // 열린 대화상자다(없으면 빈 포인터 — self-test).
    ui::CustomDialog* OpenDialog() const noexcept;
    // 열린 Advanced Copy 보고 내용이다(없으면 빈 포인터 — self-check).
    AssetAdvancedCopyReport* OpenAdvancedCopyReport() const noexcept;
    // 열린 임포트 창 내용이다(없으면 빈 포인터 — self-check).
    AssetImportOptionsView* OpenImportOptions() const noexcept;
    // 열린 충돌 창이나 임포트 창의 "나머지에도 적용" 확인란이다(없으면 빈 포인터 — self-check).
    ui::CheckBox* ApplyToAllCheck() const noexcept;

private:
    struct LifetimeToken {};

    // 열린 대화상자를 닫는다(새 물음 앞 — 닫힘 처리가 앞 물음을 Cancel·아니오로 답한다).
    void CloseOpen() noexcept;
    // 수명 표지를 만든다(처음 한 번). 실패하면 거짓이다(Warning).
    bool EnsureToken() noexcept;
    // 메시지 대화상자를 연다. 열지 못하면 거짓이다(Warning — 부른 쪽이 답한다).
    bool ShowMessage(bool error, bool question, const Text& title, const Text& message) noexcept;
    void HandleDeleteClosed(int32 result) noexcept;
    void HandleMessageClosed(bool yes) noexcept;
    void HandleImportClosed(int32 result) noexcept;
    void HandleImportOptionsClosed(int32 result) noexcept;
    void HandleAdvancedCopyClosed(int32 result) noexcept;
    // 내용·단추로 CustomDialog를 연다(열면 open_ — onClosed는 닫힐 때). 실패는 그 오류다.
    Result<void> ShowCustom(ui::CustomDialog::Args&& args,
                            ui::CustomDialog::ClosedCallback&& onClosed) noexcept;
    // 단추 줄 위에 둘 "나머지에도 적용" 확인란을 만든다(applyAll_).
    Result<void> MakeApplyToAll(const Text& text, bool checked) noexcept;
    // 확인란이 켜졌는지 답하고 놓는다. 확인란이 없으면 거짓이다.
    bool TakeApplyToAll() noexcept;
    Result<SharedPtr<ui::Element>>
    MakeImportConflictContent(const AssetBrowserImportConflict& conflict) noexcept;
    Result<SharedPtr<ui::Element>>
    MakeImportFailureContent(const AssetBrowserImportFailureList& list) noexcept;
    Result<SharedPtr<ui::Element>>
    MakeDeleteContent(const AssetBrowserDeletePrompt& prompt) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    const ui::Element& from_;
    SharedPtr<LifetimeToken> token_;
    SharedPtr<ui::CustomDialog> open_;
    DeleteCallback pendingDelete_;
    ConfirmCallback pendingConfirm_;
    ImportConflictCallback pendingImport_;
    ImportOptionsCallback pendingImportOptions_;
    // 열린 임포트 창 내용이다(답할 때 시퀀스 확인란을 읽는다).
    SharedPtr<AssetImportOptionsView> importOptions_;
    AdvancedCopyCallback pendingAdvancedCopy_;
    // 열린 Advanced Copy 보고 내용이다(답할 때 Find·Replace를 읽는다).
    SharedPtr<AssetAdvancedCopyReport> advancedCopy_;
    // 열린 충돌 창이나 임포트 창의 "나머지에도 적용" 확인란이다(물을 파일이 더 없으면 null).
    SharedPtr<ui::CheckBox> applyAll_;
    // 열린 충돌 대화상자의 첫 단추가 Overwrite인지다.
    bool overwrite_ = false;
    // 삭제 확인의 첫 단추가 Force Delete인지다.
    bool force_ = false;
};

} // namespace rocks::editor
