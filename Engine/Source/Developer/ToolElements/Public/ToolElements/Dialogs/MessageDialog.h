#pragma once

#include <UiFramework/Application/Platform.h>
#include <ToolElements/Dialogs/AppMessageCategory.h>
#include <ToolElements/Dialogs/AppMessageType.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <ToolElements/Dialogs/CustomDialog.h>

namespace rocks::ui {

class CheckBox;
class TextLabel;

// 메시지와 정해진 단추로 묻는 대화상자다(UE 에디터 SChoiceDialog — FMessageDialog::Open,
// Docs/Design/UiToolkit 41.3절 a3b). CustomDialog 위에 만든다.
//
// - 단추(첫 단추가 primary·Confirm): Ok=[OK], YesNo=[Yes, No], OkCancel=[OK, Cancel],
//   YesNoCancel=[Yes, No, Cancel], CancelRetryContinue=[Continue, Retry, Cancel],
//   YesNoYesAllNoAll=[Yes, No], YesNoYesAllNoAllCancel=[Yes, No, Cancel],
//   YesNoYesAll=[Yes, No, Yes All].
// - "Apply to All" 체크 상자는 YesNoYesAllNoAll·YesNoYesAllNoAllCancel에서만 보인다. 켜고 Yes·No를
//   누르면 결과가 YesAll·NoAll이다.
// - Escape·창 X는 Cancel이다(Cancel 단추가 없는 형식도 같다).
// - 복사 단추와 Ctrl+C(macOS Cmd+C)는 메시지를 클립보드에 쓴다.
//
// 사용 예:
//   auto dialog = SharedPtr<MessageDialog>::TryMake(allocator, allocator, shaper, platform);
//   (void)dialog.Value()->Initialize({.type = AppMessageType::YesNo,
//                                     .message = Loc("Demo.Ask", "Delete the asset?")});
//   (void)dialog.Value()->Show(*deleteButton, MessageDialog::ResultCallback::CreateLambda(
//       [](AppReturnType result) noexcept { /* Yes·No·Cancel */ }));
class ROCKS_TOOLELEMENTS_API MessageDialog : public CustomDialog {
    ROCKS_UI_ELEMENT(MessageDialog, CustomDialog)

public:
    using ResultCallback = Delegate<void(AppReturnType)>;

    struct Args {
        // 아이콘을 정한다(UE OpenMsgDlgInt 기본 Warning).
        AppMessageCategory category = AppMessageCategory::Warning;
        AppMessageType type = AppMessageType::Ok;
        Text message{};
        // 비우면 "Message"다(UE FMessageDialog 기본 제목).
        Text title{};
        // 메시지를 이 폭에서 줄바꿈한다(UE WrapMessageAt 512).
        float wrapMessageAt = 512;
    };

    // platform은 클립보드다(writeClipboardText가 없으면 복사가 Unsupported).
    MessageDialog(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~MessageDialog() noexcept override;

    // 한 번만 부른다(AlreadyExists). 형식·범주가 범위 밖이거나 wrapMessageAt이 음수·비유한이면
    // InvalidArgument, 그 밖은 CustomDialog::Initialize 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // from이 붙은 창 위 모달로 연다(CustomDialog::Show 오류). onResult는 닫힐 때 한 번 부른다.
    Result<void> Show(const Element& from, ResultCallback&& onResult) noexcept;
    // 메시지를 그 창의 언어로 풀어 클립보드에 쓴다(트리 밖이면 원문 — Element::ResolveDisplayText).
    // 클립보드가 없으면 Unsupported, 그 밖은 해석·쓰기 오류다.
    Result<void> CopyMessage() noexcept;
    // 단추가 돌려줄 값이다(Apply to All 전 — 범위 밖은 Cancel).
    AppReturnType ButtonValue(usize index) const noexcept;
    // Apply to All 체크 상자다(Initialize 전에는 빈 포인터 — 숨은 형식도 있다).
    CheckBox* ApplyToAllCheckBox() const noexcept;
    Button* CopyButton() const noexcept;
    // 본문 문구다(빈 메시지면 빈 Text).
    const Text& MessageText() const noexcept;

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

protected:
    // 복사 단추 내용 여백·Apply to All 앞 간격을 테마 키로 다시 넣는다(여백은 CustomDialog가
    // "MessageDialog.*" 키로 넣는다).
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<Element>> BuildBeforeButtons(AppMessageType type) noexcept;
    AppReturnType MapResult(int32 pressed) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Text message_;
    Array<AppReturnType> values_;
    SharedPtr<CheckBox> applyToAll_;
    SharedPtr<Button> copy_;
    // 복사 단추·Apply to All 줄이다(자식이 쥔다).
    StackPanel* beforeRow_ = nullptr;
    ResultCallback onResult_{};
    bool initialized_ = false;
};

} // namespace rocks::ui
