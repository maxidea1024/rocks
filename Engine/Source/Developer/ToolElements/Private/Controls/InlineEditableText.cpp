#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogInlineEditableText{"UiFramework.InlineEditableText"};
// 최대 길이를 넘은 글자의 오류다(UE FTextEditHelper::VerifyTextLength "TextTooLong").
constexpr TextLiteral InlineEditableTextTooLong =
    Loc("ToolElements.InlineEditableText.TooLong",
        "This text is too long. It uses {Count} characters of {Max} allowed.",
        {.note = "Count is the typed length and Max the limit, both in characters."});

} // namespace

InlineEditableText::InlineEditableText(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                       Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      text_(allocator) {
}

InlineEditableText::~InlineEditableText() noexcept {
    StopWatchingPress();
}

Result<void> InlineEditableText::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize <= 0 ||
        !math::IsFinite(args.doubleSelectDelay) || args.doubleSelectDelay < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!label || !box || !text_.TryAssign(args.text)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    fontSize_ = args.fontSize;
    typeface_ = args.typeface;
    auto ready = box.Value()->Initialize(args.text, fontSize_);
    if (ready && !args.hint.IsEmpty()) {
        ready = box.Value()->Editor().SetHintText(args.hint);
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (!ready) {
        return ready;
    }

    label_ = label.Value();
    box_ = box.Value();
    readOnly_ = args.readOnly;
    multiLine_ = args.multiLine;
    maximumLength_ = args.maximumLength;
    doubleSelectDelay_ = args.doubleSelectDelay;
    delayedLeftClick_ = args.delayedLeftClickEntersEditMode;
    isSelected_ = Move(args.isSelected);
    verify_ = Move(args.onVerifyTextChanged);
    committed_ = Move(args.onTextCommitted);
    entered_ = Move(args.onEnterEditingMode);
    exited_ = Move(args.onExitEditingMode);
    label_->SetVisibility(Visibility::HitTestInvisible);
    box_->SetVisibility(Visibility::Collapsed);
    EditableText& editor = box_->Editor();
    editor.SetRevertTextOnEscape(false);
    // 편집기가 선택을 풀거나 상자가 초점을 거두기 전에 받는다 — 이름은 Esc 한 번에 취소된다.
    editor.SetOnKeyPreview(
        Delegate<KeyReply(const KeyEvent&)>::CreateLambda([this](const KeyEvent& key) noexcept {
            if (!editing_ || key.input.type != input::InputEventType::KeyDown ||
                key.input.key != input::Key::Escape) {
                return KeyReply::Unhandled();
            }

            return CancelByEscape();
        }));
    editor.SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView text) noexcept { Revalidate(text); }));
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            HandleCommitted(text, reason);
        }));
    initialized_ = true;
    return ShapeLabel();
}

StringView InlineEditableText::GetText() const noexcept {
    return text_.View();
}

Result<void> InlineEditableText::SetText(StringView text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!text_.TryAssign(text)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto shaped = ShapeLabel();
    if (shaped) {
        shaped = box_->Editor().SetText(text);
    }

    return shaped;
}

Result<void> InlineEditableText::ShapeLabel() noexcept {
    // 모델 글자는 실행 중 값이라 FromValue로 묶는다(같은 글자면 다시 셰이핑하지 않는다).
    auto shaped = label_->BindText(BlankIfEmpty(Text::FromValue(text_.View())), shaper_,
                                   FontStyle{.typeface = typeface_, .size = fontSize_});
    InvalidateLayout();
    return shaped;
}

void InlineEditableText::SetReadOnly(bool readOnly) noexcept {
    readOnly_ = readOnly;
    if (readOnly_) {
        CancelPendingEnter();
    }
}

bool InlineEditableText::IsReadOnly() const noexcept {
    return readOnly_;
}

bool InlineEditableText::IsInEditMode() const noexcept {
    return editing_;
}

bool InlineEditableText::HasPendingEnter() const noexcept {
    return static_cast<bool>(timer_);
}

TextLabel* InlineEditableText::Label() const noexcept {
    return label_.Get();
}

EditableTextBox* InlineEditableText::Box() const noexcept {
    return box_.Get();
}

bool InlineEditableText::IsSelectedNow() const noexcept {
    return isSelected_.IsBound() && isSelected_.Execute();
}

bool InlineEditableText::HasFocus(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    return app && app->GetFocus(user).Get() == this;
}

void InlineEditableText::EnterEditingMode(uint32 user) noexcept {
    CancelPendingEnter();
    if (!initialized_ || editing_ || readOnly_) {
        return;
    }

    Application* app = Application::Find(*this);
    if (!app) {
        Log::Warning(LogInlineEditableText,
                     "Inline editing could not start: the text is not in an application tree");
        return;
    }

    // 포인터를 쥔 요소가 있으면 시작하지 않는다(UE HasAnyMouseCaptor). 끌어 놓기는 시작할 때
    // capture를 놓으므로 따로 본다.
    if (app->HasAnyPointerCapture() || app->IsDragging(user)) {
        return;
    }

    if (auto set = box_->Editor().SetText(text_.View()); !set) {
        Log::Warning(LogInlineEditableText, "Inline editing could not start: {Error}",
                     ErrorCodeName(set.Error()));
        return;
    }

    entered_.ExecuteIfBound();
    editing_ = true;
    editUser_ = user;
    focusBefore_ = WeakPtr<Element>(app->GetFocus(user));
    label_->SetVisibility(Visibility::Collapsed);
    box_->SetVisibility(Visibility::Visible);
    InvalidateLayout();
    if (auto focused = app->SetFocus(user, box_->Editor(), FocusCause::Direct); !focused) {
        Log::Warning(LogInlineEditableText, "The inline edit box could not take focus: {Error}",
                     ErrorCodeName(focused.Error()));
    }

    // 시작 글자도 검사한다(UE가 OnTextChanged를 다시 부른다 — 이미 너무 긴 이름 등).
    Revalidate(text_.View());
}

void InlineEditableText::ExitEditingMode() noexcept {
    Finish(true);
}

void InlineEditableText::CancelEditMode() noexcept {
    Revert(true);
}

void InlineEditableText::Revert(bool restoreFocus) noexcept {
    Finish(restoreFocus);
    if (!box_) {
        return;
    }

    if (auto reverted = box_->Editor().SetText(text_.View()); !reverted) {
        Log::Warning(LogInlineEditableText, "The inline edit box could not be reverted: {Error}",
                     ErrorCodeName(reverted.Error()));
    }
}

void InlineEditableText::Finish(bool restoreFocus) noexcept {
    if (!editing_) {
        return;
    }

    // 먼저 편집 상태를 끈다 — 초점을 되돌리면 편집기가 FocusLost 확정을 보내는데 무시해야 한다.
    editing_ = false;
    exited_.ExecuteIfBound();
    box_->SetVisibility(Visibility::Collapsed);
    label_->SetVisibility(Visibility::HitTestInvisible);
    if (auto cleared = box_->SetError(Text{}); !cleared) {
        Log::Warning(LogInlineEditableText, "The inline edit error could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
    }

    InvalidateLayout();
    SharedPtr<Element> before = focusBefore_.Lock();
    focusBefore_ = {};
    Application* app = Application::Find(*this);
    // 초점이 아직 편집기에 있을 때만 되돌린다(UE ExitEditingMode). 초점 잃음으로 끝나면 이미 다른
    // 곳으로 옮겨 가는 중이다.
    if (!restoreFocus || !app || app->GetFocus(editUser_).Get() != &box_->Editor()) {
        return;
    }

    const auto restored = before ? app->SetFocus(editUser_, before, FocusCause::Direct)
                                 : app->SetFocus(editUser_, SharedPtr<Element>{});
    if (!restored) {
        // 앞 초점이 사라졌거나 받을 수 없으면 초점을 비운다(보이지 않는 상자에 남기지 않는다).
        Log::Warning(LogInlineEditableText,
                     "The focus before inline editing could not be restored ({Error}); clearing",
                     ErrorCodeName(restored.Error()));
        (void)app->SetFocus(editUser_, SharedPtr<Element>{});
    }
}

bool InlineEditableText::IsTextAllowed(StringView text, Text& error) const noexcept {
    if (maximumLength_ > 0) {
        auto count = text.TryCountCodePoints();
        if (!count || count.Value() > maximumLength_) {
            const usize length = count ? count.Value() : text.ByteCount();
            error = InlineEditableTextTooLong.Format({{"Count", length}, {"Max", maximumLength_}});
            return false;
        }
    }

    return !verify_.IsBound() || verify_.Execute(text, error);
}

void InlineEditableText::Revalidate(StringView text) noexcept {
    if (!editing_) {
        return;
    }

    Text error;
    const bool allowed = IsTextAllowed(text, error);
    if (auto shown = box_->SetError(allowed ? Text{} : Move(error)); !shown) {
        Log::Warning(LogInlineEditableText, "The inline edit error could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void InlineEditableText::HandleCommitted(StringView text, TextCommitReason reason) noexcept {
    if (!editing_) {
        return;
    }

    Text error;
    if (!IsTextAllowed(text, error)) {
        if (reason == TextCommitReason::Enter) {
            // 오류를 보이고 편집에 머문다(UE OnTextBoxCommitted OnEnter).
            if (auto shown = box_->SetError(Move(error)); !shown) {
                Log::Warning(LogInlineEditableText,
                             "The inline edit error could not be shown: {Error}",
                             ErrorCodeName(shown.Error()));
            }

            return;
        }

        // 초점 잃음은 취소하고 원래 글자로 알린다(UE OnUserMovedFocus). 초점은 이미 다른 곳으로
        // 옮겨 가는 중이라 되돌리지 않는다.
        Revert(false);
        committed_.ExecuteIfBound(text_.View(), reason);
        return;
    }

    // 확정 콜백이 SetText를 부를 수 있으니 글자를 따로 쥔다.
    String committed(allocator_);
    if (!committed.TryAssign(text)) {
        Log::Warning(LogInlineEditableText,
                     "The committed inline text could not be copied; cancelling the edit");
        Revert(reason == TextCommitReason::Enter);
        committed_.ExecuteIfBound(text_.View(), reason);
        return;
    }

    Finish(reason == TextCommitReason::Enter);
    committed_.ExecuteIfBound(committed.View(), reason);
}

void InlineEditableText::StartDelayedEnter(const PointerEvent& press) noexcept {
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        Log::Warning(LogInlineEditableText,
                     "The delayed inline edit could not be scheduled: no application tree");
        return;
    }

    // 이미 예약했으면 시간은 처음 누름에서 잰다(UE도 예약이 있으면 새로 걸지 않는다). 지켜볼 누름만
    // 바꾼다.
    if (!timer_) {
        auto timer = app->StartTimer(self, doubleSelectDelay_,
                                     Delegate<void()>::CreateLambda([this]() noexcept {
                                         const uint32 user = pressUser_;
                                         timer_.Reset();
                                         EnterEditingMode(user);
                                     }));
        if (!timer) {
            Log::Warning(LogInlineEditableText,
                         "The delayed inline edit timer could not start: {Error}",
                         ErrorCodeName(timer.Error()));
            return;
        }

        timer_ = Move(timer.Value());
    }

    pressSource_ = press.source;
    pressUser_ = press.userId;
    pressPointer_ = press.pointerId;
    pressPosition_ = press.position;
    WatchPress(*app);
}

void InlineEditableText::WatchPress(Application& app) noexcept {
    StopWatchingPress();
    // 행이 누름을 capture하면 이동이 여기 오지 않는다. 경로보다 먼저 보는 전처리기로 본다.
    auto weak = app.WeakContext();
    auto watch = weak ? app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
                                                     [this](const InputPreview& input) noexcept {
                                                         if (input.pointer) {
                                                             ObservePress(*input.pointer);
                                                         }

                                                         return false;
                                                     }),
                                                 {.stage = InputPreprocessorStage::Overlay})
                      : Result<uint64>::Failure(weak.Error());
    if (!watch) {
        // 끌기를 알 수 없으면 끄는 중에 편집이 열릴 수 있어 예약도 버린다.
        Log::Warning(LogInlineEditableText,
                     "The delayed inline edit was dropped: its press cannot be watched ({Error})",
                     ErrorCodeName(watch.Error()));
        CancelPendingEnter();
        return;
    }

    pressApp_ = Move(weak.Value());
    pressWatch_ = watch.Value();
}

void InlineEditableText::StopWatchingPress() noexcept {
    if (pressWatch_ == 0) {
        return;
    }

    if (auto app = pressApp_.Lock(); app && *app) {
        (*app)->RemoveInputPreprocessor(pressWatch_);
    }

    pressWatch_ = 0;
    pressApp_ = {};
}

void InlineEditableText::ObservePress(const PointerEvent& event) noexcept {
    if (event.source != pressSource_ || event.userId != pressUser_ ||
        event.pointerId != pressPointer_) {
        return;
    }

    switch (event.type) {
    case PointerEventType::Move: {
        // 누른 채 끌기 시작하면 예약을 버린다(UE OnDragOver). 목록의 터치 팬은 요소 좌표로 같은
        // 거리에서 시작하므로 화면과 요소 좌표 가운데 큰 쪽으로 잰다.
        float moved = (event.position - pressPosition_).Length();
        AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            const Vec2 local = inverse.Apply(event.position) - inverse.Apply(pressPosition_);
            moved = math::Max(moved, local.Length());
        }

        if (moved > PointerDragThreshold) {
            CancelPendingEnter();
        }

        return;
    }

    case PointerEventType::Up:
        // 놓은 뒤 지나가는 이동은 끌기가 아니다. 예약은 그대로 둔다.
        if (event.button == input::MouseButton::Left) {
            StopWatchingPress();
        }

        return;
    case PointerEventType::Cancel:
        CancelPendingEnter();
        return;
    default:
        return;
    }
}

void InlineEditableText::CancelPendingEnter() noexcept {
    timer_.Reset();
    StopWatchingPress();
}

bool InlineEditableText::SupportsKeyboardFocus() const noexcept {
    // 선택을 다른 요소가 관리하면 초점을 받지 않는다(UE SupportsKeyboardFocus).
    return initialized_ && !isSelected_.IsBound();
}

KeyReply InlineEditableText::CancelByEscape() noexcept {
    // 원래 글자로 되돌리고 알린다(UE OnCleared).
    CancelEditMode();
    committed_.ExecuteIfBound(text_.View(), TextCommitReason::Cleared);
    return KeyReply::Handled();
}

KeyReply InlineEditableText::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown) {
        if (editing_ && key.input.key == input::Key::Escape) {
            return CancelByEscape();
        }

        if (!editing_ && key.input.key == input::Key::F2) {
            EnterEditingMode(key.user);
            return KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

PointerReply InlineEditableText::OnPointerEvent(const PointerEvent& event) noexcept {
    // 터치 누름의 단추는 늘 왼쪽이다. UE도 처리하지 않은 터치를 마우스 왼쪽 누름으로 다룬다
    // (Docs/Design/UiToolkit 20.18절).
    if (editing_ || event.type != PointerEventType::Down ||
        event.button != input::MouseButton::Left) {
        return Element::OnPointerEvent(event);
    }

    if (event.clickCount >= 2) {
        // 두 번 누르기: 지연이 없을 때만 시작하고, 지연 예약은 취소한다(UE
        // OnMouseButtonDoubleClick).
        if (doubleSelectDelay_ > 0) {
            CancelPendingEnter();
            return Element::OnPointerEvent(event);
        }

        if (!readOnly_ && (isSelected_.IsBound() ? IsSelectedNow() : HasFocus(event.userId))) {
            EnterEditingMode(event.userId);
        }

        return PointerReply{.handled = true};
    }

    const Application* app = Application::Find(*this);
    if (!delayedLeftClick_ || doubleSelectDelay_ <= 0 ||
        (app && (app->IsControlDown(event.userId) || app->IsShiftDown(event.userId)))) {
        return Element::OnPointerEvent(event);
    }

    if (isSelected_.IsBound()) {
        // 누름 전에 이미 선택돼 있었으면 예약한다 — 자식이 먼저 받으므로 행 선택 전 상태다.
        if (IsSelectedNow() && !readOnly_) {
            StartDelayedEnter(event);
        }

        // 처리하지 않아 행 선택·끌기가 이어진다.
        return Element::OnPointerEvent(event);
    }

    if (HasFocus(event.userId) && !readOnly_) {
        EnterEditingMode(event.userId);
        return PointerReply{.handled = true};
    }

    return Element::OnPointerEvent(event);
}

Vec2 InlineEditableText::ComputeDesiredSize(float) const noexcept {
    if (editing_) {
        return box_ ? box_->GetDesiredSize() : Vec2{};
    }

    return label_ ? label_->GetDesiredSize() : Vec2{};
}

Result<void> InlineEditableText::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (editing_) {
        const float height =
            multiLine_ ? math::Min(geometry.size.y, box_->GetDesiredSize().y) : geometry.size.y;
        return box_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, height}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    if (multiLine_) {
        return label_->ArrangeIfNeeded(
            geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    // 레이블은 세로 가운데다(UE STextBlock이 행 높이 안에 VAlign Center로 놓인다).
    const Vec2 label = label_->GetDesiredSize();
    const float top = (geometry.size.y - label.y) * 0.5f;
    return label_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, label.y}, {1, 0, 0, 1, 0, top}, {}, {}));
}

} // namespace rocks::ui
