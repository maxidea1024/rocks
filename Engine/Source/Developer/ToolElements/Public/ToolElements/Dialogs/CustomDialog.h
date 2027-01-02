#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <UiCore/ModalWindowService.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Frame.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>

namespace rocks::ui {

class Button;
class StackPanel;
class TextShaper;
class UniformGrid;

// 비운 대화상자 여백을 찾을 테마 키다(Docs/Design/UiToolkit 42.7절 UWS3a1). 파생 대화상자가 자기
// 키를 준다(MessageDialog — UE SChoiceDialog 값). 비어 있으면 InvalidArgument다.
struct CustomDialogPaddingKeys {
    const MetricKey<Vec4>* root = &CustomDialogRootPaddingMetric;
    const MetricKey<Vec4>* buttonArea = &CustomDialogButtonAreaPaddingMetric;
    const MetricKey<Vec4>* contentArea = &CustomDialogContentAreaPaddingMetric;
};

// 아무 요소나 내용으로 두고 단추 줄을 붙인 대화상자다(UE SCustomDialog — Docs/Design/UiToolkit
// 41.3절 a3b). 모달 창(a3a OpenModalWindow) 안의 내용이고, 결과는 콜백으로 받는다(차단 대기 없음).
//
// - 배치: 바탕(테마 Panel — UE ToolPanel.GroupBorder)과 rootPadding 안에 [아이콘 | 내용] 줄과
//   [beforeButtons | 단추들(오른쪽)] 줄이다. 내용이 scrollBoxMaxHeight보다 높으면 세로로
//   스크롤한다. 정하지 않은 여백과 아이콘 뒤·단추 앞 간격은 테마 키(paddingKeys·
//   "CustomDialog.IconGap"·"CustomDialog.ButtonGap")를 따른다.
// - 단추를 누르면 LastPressedButton에 번호를 남기고, autoClose면 창을 닫은 뒤 단추 콜백, 그 다음
//   onClosed(번호)를 부른다.
// - 키: Enter는 Confirm 단추, Escape는 Cancel 단추(없으면 열린 창을 CustomDialogClosed로 닫는다).
//   초점 단추가 Enter를 먼저 받는다(UE SButton). 꺼진 단추는 단축키로도 눌리지 않는다. 자동
//   반복·수식 키(Ctrl·Shift·Alt·Cmd)가 붙은 키는 받지 않는다(UE FDialogCommands 조합).
// - 창 X·Alt+F4, 그리고 호스트가 창을 뺀 경우(owner 창이 빠짐)는 CustomDialogClosed로 닫는다.
// - 닫힌 뒤(창이 다음 프레임에 빠지기 전) 들어온 누름·키는 무시한다.
// - 처음 초점(UE 규칙): focus 단추(마지막), 없으면 마지막 primary·Confirm 단추, 없으면 마지막
//   단추다. 열 때 한 번 준다.
//
// 수명: 열린 동안은 모달 창이 대화상자를 쥔다. 콜백 안에서 대화상자를 놓아도 된다.
//
// 사용 예:
//   auto dialog = SharedPtr<CustomDialog>::TryMake(allocator, allocator, shaper);
//   CustomDialogButton buttons[] = {{.text = ui::CommonText::Ok,
//                                    .role = CustomDialogButtonRole::Confirm, .primary = true},
//                                   {.text = ui::CommonText::Cancel,
//                                    .role = CustomDialogButtonRole::Cancel}};
//   (void)dialog.Value()->Initialize({.title = Loc("Demo.Title", "Hello"), .content = body,
//                                     .buttons = buttons});
//   (void)dialog.Value()->Show(*openButton, CustomDialog::ClosedCallback::CreateLambda(
//       [](int32 result) noexcept { /* 0 = OK, 1 = Cancel, -1 = 닫음 */ }));
class ROCKS_TOOLELEMENTS_API CustomDialog : public Frame,
                                            public EnableSharedFromThis<CustomDialog> {
    ROCKS_UI_ELEMENT(CustomDialog, Frame)

public:
    // 닫힌 결과다(누른 단추 번호, 단추 없이 닫혔으면 CustomDialogClosed).
    using ClosedCallback = Delegate<void(int32)>;

    struct Args {
        Text title{};
        // 단추 위 내용이다(필수 — 다른 트리에 없어야 한다).
        SharedPtr<Element> content{};
        // 단추다(Initialize가 원소를 옮겨 간다 — 콜백은 비워진다).
        Span<CustomDialogButton> buttons{};
        // 내용 왼쪽 아이콘이다(비면 없음 — UE Icon). iconSize가 0이면 24다.
        VectorImageKey icon{};
        ThemeSlot iconColor = ThemeSlot::Foreground;
        Vec2 iconSize{};
        // 아이콘의 세로 정렬이다(UE VAlignIcon — 기본 가운데).
        StackAlignment iconAlignment = StackAlignment::Center;
        // 단추 줄 왼쪽 칸이다(UE BeforeButtons — 비면 없음).
        SharedPtr<Element> beforeButtons{};
        // 여백은 (왼, 위, 오른, 아래)다. 비우면 paddingKeys의 테마 키를 따르고(기본 키는 UE 기본값
        // 4·(20, 16, 0, 0)·0), 주면 그 값에 고정한다.
        Optional<Vec4> rootPadding{};
        Optional<Vec4> buttonAreaPadding{};
        Optional<Vec4> contentAreaPadding{};
        CustomDialogPaddingKeys paddingKeys{};
        bool useScrollBox = true;
        float scrollBoxMaxHeight = 300;
        bool autoCloseOnButtonPress = true;
        // 창 X·Alt+F4로 닫아도 되는지다. 거짓을 돌려주면 그대로 둔다(하던 일을 멈추고 끝나면 스스로
        // Close를 부른다). 비우면 늘 닫는다. Close와, 호스트가 창을 뺀 것은 묻지 않는다.
        //
        // 사용 예:
        //   .canClose = Delegate<bool()>::CreateLambda([this]() noexcept { return !IsSaving(); })
        Delegate<bool()> canClose{};
        // 창 client 크기다(0이면 내용에 맞춤 — UE ESizingRule::Autosized).
        Vec2 clientSize{};
        // 단추 최소 폭이다(UE StandardDialog.MinDesiredSlotWidth — 0이면 없음).
        float minButtonWidth = 0;
        // 참이면 모든 단추가 가장 넓은 단추 폭이다(UE SChoiceDialog SUniformGridPanel).
        bool uniformButtons = false;
    };

    CustomDialog(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~CustomDialog() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼·내용이 없거나 길이가 음수·비유한이면 InvalidArgument,
    // 글자 풀기·셰이핑·할당 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // from이 붙은 창 위 모달로 연다. Initialize 전이거나 SharedPtr로 만들지 않았으면 NotReady,
    // 이미 열려 있으면 AlreadyExists, 그 밖은 OpenModalWindow 오류(서비스 없음 NotReady)다.
    // 닫은 창은 다음 프레임에 빠지므로 그 전에(onClosed 안 포함) 다시 열면 InvalidArgument다(내용이
    // 아직 닫힌 창에 붙어 있다). onClosed는 닫힐 때 한 번 부른다.
    Result<void> Show(const Element& from, ClosedCallback&& onClosed) noexcept;
    // 열린 대화상자를 result로 닫는다(onClosed(result)). 열려 있지 않으면 NotReady다. 창 닫기
    // 실패는 Warning 로그이고 결과는 그대로 알린다.
    Result<void> Close(int32 result = CustomDialogClosed) noexcept;
    bool IsOpen() const noexcept;
    // 마지막으로 누른 단추 번호다(없으면 CustomDialogClosed — 열 때마다 비운다).
    int32 LastPressedButton() const noexcept;
    // 단추를 누른 것과 같다(키·시험 — 범위 밖은 InvalidArgument, 꺼진 단추·닫힌 대화상자는
    // NotReady — autoClose를 끈 대화상자도 열려 있어야 한다).
    Result<void> PressButton(usize index) noexcept;
    usize ButtonCount() const noexcept;
    Button* ButtonAt(usize index) const noexcept;
    // 범위 밖은 InvalidArgument다(UE ButtonIsEnabled 대신).
    Result<void> SetButtonEnabled(usize index, bool enabled) noexcept;
    // 열 때 초점을 받는 단추 번호다(단추가 없으면 빈 값).
    Optional<usize> InitialFocusButton() const noexcept;
    // 열린 모달 창 번호다(닫혀 있으면 0).
    ModalWindowId ModalId() const noexcept;

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

protected:
    // 정하지 않은 여백과 간격을 테마 키로 다시 넣는다. 파생 대화상자가 재정의하면 먼저 부른다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 푼 배치 값이다(명시 값, 아니면 테마 키).
    struct Spacing {
        Vec4 root{};
        Vec4 buttonArea{};
        Vec4 contentArea{};
        float iconGap = 0;
        float buttonGap = 0;
        bool operator==(const Spacing&) const noexcept = default;
    };

    struct DialogButton {
        SharedPtr<Button> button;
        Delegate<void()> onClicked;
        CustomDialogButtonRole role = CustomDialogButtonRole::Custom;
    };

    Result<SharedPtr<Element>> BuildContentRow(Args& args) noexcept;
    Result<SharedPtr<Element>> BuildButtonRow(Args& args) noexcept;
    Result<SharedPtr<Button>> MakeButton(CustomDialogButton& source, usize index) noexcept;
    // 창을 닫고(열려 있으면) 결과를 알린다. pressed가 있으면 그 단추 콜백을 그 사이에 부른다.
    void Finish(int32 result, Delegate<void()>* pressed) noexcept;
    // 호스트가 CloseModal 없이 창을 뺐다(ModalWindowRequest::onRemoved).
    void HandleRemoved() noexcept;
    void FocusInitialButton() noexcept;
    // host가 없으면 붙은 집합에서 찾는다(붙기 전이면 기본 단계 값).
    Spacing ResolveSpacing(const UiHostServices* host) const noexcept;
    Result<void> ApplySpacing(const Spacing& spacing) noexcept;
    void ResetLayoutHandles() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Text title_{};
    Array<DialogButton> buttons_;
    Optional<usize> confirm_{};
    Optional<usize> cancel_{};
    Optional<usize> initialFocus_{};
    ClosedCallback onClosed_{};
    Delegate<bool()> canClose_{};
    Vec2 clientSize_{};
    Optional<Vec4> rootPadding_{};
    Optional<Vec4> buttonAreaPadding_{};
    Optional<Vec4> contentAreaPadding_{};
    CustomDialogPaddingKeys paddingKeys_{};
    Spacing spacing_{};
    // 간격을 다시 넣을 칸이다(자식이 쥔다 — 없는 칸은 nullptr).
    StackPanel* column_ = nullptr;
    StackPanel* contentRow_ = nullptr;
    Element* buttonRow_ = nullptr;
    Element* icon_ = nullptr;
    Element* body_ = nullptr;
    UniformGrid* buttonGrid_ = nullptr;
    StackPanel* buttonLine_ = nullptr;
    ModalWindowId modalId_ = 0;
    int32 lastPressed_ = CustomDialogClosed;
    bool autoClose_ = true;
    bool initialized_ = false;
    bool open_ = false;
};

} // namespace rocks::ui
