#pragma once

#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/Typeface.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class Application;
class EditableTextBox;
class TextLabel;
class TextShaper;
class UiTimer;

// 이미 선택된 항목을 다시 누른 뒤 편집을 시작하기까지의 시간이다(UE SInlineEditableTextBlock
// DoubleSelectDelay 기본 0.5초 — Docs/Design/UiToolkit 26.8절).
inline constexpr double InlineEditDoubleSelectDelaySeconds = 0.5;

// 제자리 이름 편집이다(Docs/Design/UiToolkit 26.8절 — UE SInlineEditableTextBlock). 보통은 글자
// 레이블이고, 편집 중에는 한 줄 EditableTextBox(초점 받을 때 전체 선택)로 바뀐다. Outliner·Content
// Browser 행의 이름 칸이 쓴다.
//
// 편집 시작:
//   - F2(이 요소에 초점이 있을 때 — 선택 질의가 있으면 초점을 받지 않으므로 행이 F2 명령에서
//     EnterEditingMode를 부른다).
//   - 선택 질의가 있으면: 이미 선택된 항목을 다시 누르고 doubleSelectDelay가 지나면(그 사이 두 번
//     누르기·누른 채 끌기면 취소 — 행이 누름을 capture해도 안다, Ctrl·Shift를 누른 채 누르면
//     예약하지 않는다). 행이 다른 항목에 다시 묶이면 CancelPendingEnter로 예약을 버린다. 누름은
//     처리하지 않아 행의 선택·끌기가 그대로 동작한다.
//   - 선택 질의가 없으면: 초점이 있는 상태에서 누르기.
//   - doubleSelectDelay가 0이면 위 지연 대신 두 번 누르기(선택 질의가 없으면 초점이 있을 때).
//   - EnterEditingMode(user).
//   읽기 전용이거나 어떤 포인터 capture가 있으면 시작하지 않는다(UE HasAnyMouseCaptor).
//
// 편집 끝:
//   - Enter: 검사(최대 길이·검사 콜백) — 실패하면 상자에 오류를 보이고 편집에 머문다. 통과하면
//     확정 콜백(새 글자, Enter).
//   - 초점 잃음: 검사가 통과하면 확정, 아니면 취소하고 확정 콜백(원래 글자, FocusLost). 어느
//     쪽이든 초점은 되돌리지 않는다(이미 다른 곳으로 옮겨 가는 중이다).
//   - Esc: 취소하고 확정 콜백(원래 글자, Cleared).
//   UE와 같이 원래 글자(GetText)는 확정 콜백이 SetText로 바꿀 때만 바뀐다 — 모델이 이름을 정한다
//   (이름 바꾸기를 거절하면 SetText를 부르지 않는다). 편집 시작·끝 콜백이 따로 있다.
//
// 사용 예(Outliner 행):
//   auto name = SharedPtr<InlineEditableText>::TryMake(allocator, allocator, shaper, platform);
//   (void)name.Value()->Initialize({.text = actor.Name(), .fontSize = 13,
//       .isSelected = Delegate<bool()>::CreateLambda([row]() noexcept { return row->IsSelected();
//       }), .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
//           [&, target = name.Value().Get()](StringView text, TextCommitReason reason) noexcept {
//               if (reason != TextCommitReason::Cleared && outliner.Rename(actor, text)) {
//                   (void)target->SetText(text);
//               }
//           })});
class ROCKS_TOOLELEMENTS_API InlineEditableText final : public Element {
    ROCKS_UI_ELEMENT(InlineEditableText, Element)

public:
    struct Args {
        // 모델 글자(이름)다 — 실행 중 값이라 StringView다.
        StringView text{};
        // 비었을 때 보일 힌트다(표시 문구 — 빈 Text면 힌트 없음, Docs/Design/Localization 9.2c절).
        Text hint{};
        float fontSize = 0;
        // 편집하지 않을 때 보이는 글의 typeface다. 편집 상자는 늘 Regular다.
        Typeface typeface = Typeface::Regular;
        bool readOnly = false;
        // 이름을 여러 줄로 보인다(UE Content Browser 타일). 레이블이 받은 자리 전체를 쓰고 위에서
        // 시작한다. 줄바꿈과 넘침은 Label()에 정한다. 편집 상자는 이때도 한 줄이고 자리의 위에
        // 놓인다. 거짓이면 한 줄이고 세로 가운데다.
        bool multiLine = false;
        // 코드 포인트 수 상한이다(0이면 없음 — UE MaximumLength).
        usize maximumLength = 0;
        double doubleSelectDelay = InlineEditDoubleSelectDelaySeconds;
        // 거짓이면 선택된 항목 다시 누르기로 시작하지 않는다(UE DelayedLeftClickEntersEditMode).
        bool delayedLeftClickEntersEditMode = true;
        // 선택을 다른 요소(행)가 관리하면 묶는다. 묶으면 이 요소는 초점을 받지 않는다.
        Delegate<bool()> isSelected{};
        // 거짓을 돌려주면 error에 문구를 둔다(UE OnVerifyTextChanged).
        Delegate<bool(StringView, Text&)> onVerifyTextChanged{};
        Delegate<void(StringView, TextCommitReason)> onTextCommitted{};
        Delegate<void()> onEnterEditingMode{};
        Delegate<void()> onExitEditingMode{};
    };

    InlineEditableText(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept;
    ~InlineEditableText() noexcept override;

    // 레이블·상자를 만든다. 한 번만 부른다(AlreadyExists). shaper가 없거나 글꼴 크기가 양의
    // 유한수가 아니거나 지연이 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 원래 글자(모델 이름)다. 편집 중의 글자는 Box()->Editor().GetText()다.
    StringView GetText() const noexcept;
    // 원래 글자를 바꾼다(레이블과 편집 상자 모두 — 알리지 않는다).
    Result<void> SetText(StringView text) noexcept;
    // 편집하지 않을 때 보이는 글의 typeface를 바꾼다. 다른 항목을 다시 묶는 행이 쓴다.
    Result<void> SetTypeface(Typeface typeface) noexcept;
    void SetReadOnly(bool readOnly) noexcept;
    bool IsReadOnly() const noexcept;
    // 편집을 시작한다(위 조건). 초점은 user의 것을 상자로 옮기고, 끝나면 되돌린다.
    void EnterEditingMode(uint32 user = 0) noexcept;
    // 편집을 끝낸다(확정 콜백 없이 — 글자는 상자에 남는다). 편집 중이 아니면 아무것도 안 한다.
    void ExitEditingMode() noexcept;
    // 끝내고 상자를 원래 글자로 되돌린다(확정 콜백 없음).
    void CancelEditMode() noexcept;
    // 다시 누르기 지연 예약을 버린다(행이 다른 항목에 다시 묶일 때 — 예약은 앞 항목의 것이다).
    void CancelPendingEnter() noexcept;
    bool IsInEditMode() const noexcept;
    // 시험: 다시 누르기 지연이 예약되어 있는지, 레이블·상자.
    bool HasPendingEnter() const noexcept;
    TextLabel* Label() const noexcept;
    EditableTextBox* Box() const noexcept;

    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    bool IsSelectedNow() const noexcept;
    bool HasFocus(uint32 user) const noexcept;
    bool IsTextAllowed(StringView text, Text& error) const noexcept;
    void Revalidate(StringView text) noexcept;
    void HandleCommitted(StringView text, TextCommitReason reason) noexcept;
    void Finish(bool restoreFocus) noexcept;
    // 끝내고 상자를 원래 글자로 되돌린다. restoreFocus면 편집 전 초점으로 돌린다.
    void Revert(bool restoreFocus) noexcept;
    void StartDelayedEnter(const PointerEvent& press) noexcept;
    // 예약을 건 누름을 놓을 때까지 지켜본다(ObservePress). 붙이지 못하면 예약을 버린다.
    void WatchPress(Application& app) noexcept;
    void StopWatchingPress() noexcept;
    void ObservePress(const PointerEvent& event) noexcept;
    Result<void> ShapeLabel() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    Typeface typeface_ = Typeface::Regular;
    bool initialized_ = false;
    bool readOnly_ = false;
    bool multiLine_ = false;
    bool editing_ = false;
    bool delayedLeftClick_ = true;
    usize maximumLength_ = 0;
    double doubleSelectDelay_ = InlineEditDoubleSelectDelaySeconds;
    String text_;
    SharedPtr<TextLabel> label_;
    SharedPtr<EditableTextBox> box_;
    SharedPtr<UiTimer> timer_;
    // 예약을 건 누름이다(누른 채 끌 때만 예약을 버린다 — UE OnDragOver).
    PointerSource pressSource_ = PointerSource::Mouse;
    uint32 pressUser_ = 0;
    uint32 pressPointer_ = 0;
    Vec2 pressPosition_{};
    // 그 누름을 지켜보는 입력 전처리기 번호(없으면 0)와 붙인 Application이다.
    WeakPtr<Application*> pressApp_;
    uint64 pressWatch_ = 0;
    uint32 editUser_ = 0;
    WeakPtr<Element> focusBefore_;
    Delegate<bool()> isSelected_;
    Delegate<bool(StringView, Text&)> verify_;
    Delegate<void(StringView, TextCommitReason)> committed_;
    Delegate<void()> entered_;
    Delegate<void()> exited_;
};

} // namespace rocks::ui
