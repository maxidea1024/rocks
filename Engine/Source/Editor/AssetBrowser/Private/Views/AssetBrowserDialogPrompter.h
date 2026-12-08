#pragma once

#include "../Actions/AssetBrowserPrompter.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Asset Browser 물음을 ToolElements 대화상자로 묻는다(Docs/Design/RocksStrata 22.5절 ST8a5b 1·4·6):
// 삭제 확인은 CustomDialog(개수 + 고른 것 밖 참조자 목록 + 경고, [Delete|Force Delete][Cancel]),
// 편집 버리기는 MessageDialog(YesNo), 실패는 MessageDialog(Ok, Error 범주)다. 한 번에 대화상자
// 하나다(동작이 한 번에 하나라서 — 열린 채 또 물으면 Warning과 함께 앞 물음을 Cancel로 닫는다).
// 대화상자를 열지 못하면(모달 서비스 없음 등) Warning을 남기고 Cancel·아니오로 답한다.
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
    void ShowFailure(const AssetBrowserFailure& failure) noexcept override;

    // 열린 대화상자다(없으면 빈 포인터 — self-test).
    ui::CustomDialog* OpenDialog() const noexcept;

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
    Result<SharedPtr<ui::Element>>
    MakeDeleteContent(const AssetBrowserDeletePrompt& prompt) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    const ui::Element& from_;
    SharedPtr<LifetimeToken> token_;
    SharedPtr<ui::CustomDialog> open_;
    DeleteCallback pendingDelete_;
    ConfirmCallback pendingConfirm_;
    // 삭제 확인의 첫 단추가 Force Delete인지다.
    bool force_ = false;
};

} // namespace rocks::editor
