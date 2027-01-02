#include "MessageLogMessageRow.h"
#include "MessageLogMessageSource.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 목록 둘레 여백과 목록 아래 줄의 왼쪽·위 여백이다(UE SMessageLogListing.cpp 59·95행).
constexpr float MessageListPadding = 6.0f;
constexpr float MessageListBarPadding = 6.0f;
// 아래 줄 부품 사이 간격이다.
constexpr float MessageListBarGap = 8.0f;
// 안내 글의 여백이다.
constexpr Vec4 MessageListEmptyPadding{2, 4, 2, 4};
// CLEAR 글 둘레 여백이다(UE SMessageLogListing.cpp 152행).
constexpr Vec4 MessageListClearPadding{6.5f, 2, 6.5f, 2};

constexpr TextLiteral MessageLogShowText =
    Loc("Shell.MessageLog.Show", "SHOW", {.note = "Menu button that filters messages by type."});
constexpr TextLiteral MessageLogShowToolTipText =
    Loc("Shell.MessageLog.ShowToolTip", "Only show messages of the selected types");
constexpr TextLiteral MessageLogClearText = Loc("Shell.MessageLog.Clear", "CLEAR");
constexpr TextLiteral MessageLogClearToolTipText =
    Loc("Shell.MessageLog.ClearToolTip", "Clear the messages in this log");
constexpr TextLiteral MessageLogErrorsText = Loc("Shell.MessageLog.Errors", "Errors");
constexpr TextLiteral MessageLogWarningsText = Loc("Shell.MessageLog.Warnings", "Warnings");
constexpr TextLiteral MessageLogInfoText = Loc("Shell.MessageLog.Info", "Info");
constexpr TextLiteral MessageLogOpenSourceText = Loc("Shell.MessageLog.OpenSource", "Open Source");

ui::StackSlot MessageListEmptySlot() noexcept {
    return {.before = MessageListEmptyPadding.y,
            .after = MessageListEmptyPadding.w,
            .crossBefore = MessageListEmptyPadding.x,
            .crossAfter = MessageListEmptyPadding.z};
}

// 메시지의 위치를 열 수 있는지다(listing이 여는 물체·에셋이거나 파일).
bool CanOpenMessage(const MessageLogListing& listing, usize message) noexcept {
    return listing.CanOpen(message) || listing.At(message).location.HasPath();
}

} // namespace

MessageLogListView::MessageLogListView(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), visible_(allocator) {
}

MessageLogListView::~MessageLogListView() noexcept = default;

Result<void> MessageLogListView::Initialize(MessageLogListViewArgs&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = Move(args.shaper);
    sourceCode_ = args.sourceCode;
    platform_ = args.platform;
    auto rows = SharedPtr<MessageLogMessageSource>::TryMake(allocator_, *this);
    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto rowMenu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    auto status = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!frame || !rows || !content || !bar || !rowMenu || !status) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto messages =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, rows.Value().ToSharedRef());
    if (!messages) {
        return Result<void>::Failure(messages.Error());
    }

    rows_ = rows.Value();
    frame_ = frame.Value();
    content_ = content.Value();
    bar_ = bar.Value();
    rowMenu_ = rowMenu.Value();
    status_ = status.Value();
    messages_ = messages.Value();
    if (args.hasFilter) {
        if (auto built = BuildShowMenu(); !built) {
            return built;
        }
    }

    if (auto built = BuildClearButton(); !built) {
        return built;
    }

    if (args.emptyText.IsValid()) {
        auto empty = ui::MakePlainLabel(allocator_, shaper_, args.emptyText, ui::NormalFontSize);
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        empty_ = empty.Value();
        empty_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
        empty_->SetVisibility(ui::Visibility::Collapsed);
    }

    status_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    status_->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = BuildBar(*bar_);
    if (built) {
        built = messages_->SetRowHeight(MessageLogMessageRowHeight);
    }

    if (built && empty_) {
        built = content_->TryAddSlot(empty_, MessageListEmptySlot());
    }

    if (built) {
        built = content_->TryAddSlot(messages_, ui::Fill(1));
    }

    if (built) {
        built = content_->TryAddSlot(
            bar_, {.before = MessageListBarPadding, .crossBefore = MessageListBarPadding});
    }

    if (built) {
        built = frame_->Construct({.content = content_,
                                   .padding = Vec4{MessageListPadding, MessageListPadding,
                                                   MessageListPadding, MessageListPadding}});
    }

    if (built) {
        built = frame_->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
    }

    if (built) {
        built = TryAddChild(frame_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (!built) {
        return built;
    }

    rowMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &MessageLogListView::MakeRowMenu));
    messages_->SetSelectionMode(ui::ListSelectionMode::Multi);
    // 두 번 누르기는 고른 뒤 알린다(ListView). 그 메시지의 위치를 연다.
    messages_->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
            const usize row = RowOf(key);
            if (EnsureCurrent() && row < VisibleCount()) {
                OpenMessage(VisibleMessage(row), true);
            }
        }));
    initialized_ = true;
    Rebuild();
    return Result<void>::Success();
}

Result<void> MessageLogListView::BuildShowMenu() noexcept {
    auto show = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, MessageLogShowText, ui::NormalFontSize);
    if (!show || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    show_ = show.Value();
    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    // 기본 버튼 모양의 콤보 단추다(UE ButtonStyle "Button").
    ui::ComboBoxStyle style = ui::DefaultComboBoxStyle();
    style.comboButton = ui::DefaultComboButtonStyle();
    style.comboButton.button = ui::DefaultButtonStyle();
    style.contentPadding = {};
    Result<void> built =
        show.Value()->Construct({.content = label.Value(),
                                 .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                     this, &MessageLogListView::MakeShowMenu)});
    if (built) {
        built = show.Value()->SetComboStyle(style);
    }

    if (built) {
        built = ui::SetTextToolTip(*show_, allocator_, shaper_, Text(MessageLogShowToolTipText));
    }

    return built;
}

Result<void> MessageLogListView::BuildClearButton() noexcept {
    auto clear = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, MessageLogClearText, ui::NormalFontSize);
    if (!clear || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    clear_ = clear.Value();
    clear_->SetVisibility(ui::Visibility::Collapsed);
    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    MessageLogListView* self = this;
    auto built = clear_->Construct({.content = label.Value(),
                                    .contentPadding = MessageListClearPadding,
                                    .verticalAlignment = ui::StackAlignment::Center,
                                    .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                        // 낡은 목록이면 다시 짓기만 한다.
                                        if (MessageLogListing* listing = self->Listing();
                                            self->EnsureCurrent() && listing != nullptr &&
                                            listing->AllowsClear()) {
                                            listing->Clear();
                                            self->Refresh();
                                        }
                                    })});
    if (built) {
        built = ui::SetTextToolTip(*clear_, allocator_, shaper_, Text(MessageLogClearToolTipText));
    }

    return built;
}

Result<void> MessageLogListView::BuildBar(ui::HorizontalStack& bar) noexcept {
    if (show_) {
        if (auto added = bar.TryAddSlot(show_, {.alignment = ui::StackAlignment::Center}); !added) {
            return added;
        }
    }

    if (auto cut = ui::EnableEllipsis(*status_, allocator_, shaper_, ui::NormalFontSize); !cut) {
        return cut;
    }

    if (auto added = bar.TryAddSlot(status_, {.rule = ui::StackSizeRule::Fill,
                                              .before = show_ ? MessageListBarGap : 0.0f,
                                              .alignment = ui::StackAlignment::Center});
        !added) {
        return added;
    }

    return bar.TryAddSlot(clear_,
                          {.before = MessageListBarGap, .alignment = ui::StackAlignment::Center});
}

void MessageLogListView::SetSource(MessageLogListSource* source) noexcept {
    source_ = source;
    if (initialized_) {
        if (source_ != nullptr && source_->Version() == 0) {
            source_->Update();
        }

        Rebuild();
    }
}

void MessageLogListView::Refresh() noexcept {
    if (!initialized_ || source_ == nullptr || IsCurrent()) {
        return;
    }

    if (source_->Version() == 0) {
        source_->Update();
    }

    Rebuild();
}

bool MessageLogListView::IsCurrent() const noexcept {
    if (!initialized_) {
        return false;
    }

    if (source_ == nullptr) {
        return true;
    }

    // 고름이 낡은 동안에는 listing을 만지지 않는다.
    const uint64 version = source_->Version();
    if (version == 0 || version != sourceVersion_) {
        return false;
    }

    const MessageLogListing* listing = source_->Listing();
    return listing == nullptr || listing->Version() == listingVersion_;
}

bool MessageLogListView::EnsureCurrent() noexcept {
    if (IsCurrent()) {
        return true;
    }

    Refresh();
    return false;
}

MessageLogListing* MessageLogListView::Listing() const noexcept {
    return source_ != nullptr && source_->Version() != 0 ? source_->Listing() : nullptr;
}

bool MessageLogListView::IsSeverityShown(MessageLogSeverity severity) const noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        return showErrors_;
    case MessageLogSeverity::Warning:
        return showWarnings_;
    case MessageLogSeverity::Info:
        return showInfo_;
    }
}

void MessageLogListView::SetSeverityShown(MessageLogSeverity severity, bool shown) noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        showErrors_ = shown;
        break;
    case MessageLogSeverity::Warning:
        showWarnings_ = shown;
        break;
    case MessageLogSeverity::Info:
        showInfo_ = shown;
        break;
    }

    Rebuild();
}

Result<void> MessageLogListView::SelectedMessages(Array<usize>& out) const noexcept {
    out.Clear();
    if (!IsCurrent()) {
        return Result<void>::Success();
    }

    for (usize row = 0; row < visible_.Size(); ++row) {
        if (messages_->IsSelected(KeyOf(row))) {
            if (auto added = out.TryPushBack(visible_[row]); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MessageLogListView::SelectRow(usize row) noexcept {
    if (row >= visible_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    messages_->ClearSelection();
    return messages_->SetItemSelection(KeyOf(row), true);
}

Result<void> MessageLogListView::SelectedText(String& out) const noexcept {
    out.Clear();
    const MessageLogListing* listing = Listing();
    if (listing == nullptr) {
        return Result<void>::Success();
    }

    Array<usize> selected(allocator_);
    if (auto collected = SelectedMessages(selected); !collected) {
        return collected;
    }

    StringBuilder<512> line(allocator_);
    for (usize at = 0; at < selected.Size(); ++at) {
        line.Clear();
        if (auto appended = listing->AppendCopyText(selected[at], line); !appended) {
            return appended;
        }

        if (at != 0) {
            if (auto separated = out.TryAppend("\n"); !separated) {
                return separated;
            }
        }

        if (auto appended = out.TryAppend(line.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

void MessageLogListView::CopySelected() noexcept {
    if (!EnsureCurrent()) {
        return;
    }

    String text(allocator_);
    if (auto made = SelectedText(text); !made) {
        Log::Warning(LogEditorFramework, "The Message Log could not copy the messages ({Error})",
                     ErrorCodeName(made.Error()));
        return;
    }

    if (text.IsEmpty()) {
        return;
    }

    if (!platform_.writeClipboardText) {
        Log::Warning(LogEditorFramework,
                     "The Message Log has no clipboard in this run; the messages are not copied");
        return;
    }

    if (auto written = platform_.writeClipboardText(text.View()); !written) {
        Log::Warning(LogEditorFramework, "The Message Log could not copy the messages ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

bool MessageLogListView::CanOpenSelected() const noexcept {
    const MessageLogListing* listing = Listing();
    if (listing == nullptr || !IsCurrent()) {
        return false;
    }

    for (usize row = 0; row < visible_.Size(); ++row) {
        if (messages_->IsSelected(KeyOf(row)) && CanOpenMessage(*listing, visible_[row])) {
            return true;
        }
    }

    return false;
}

void MessageLogListView::OpenSelected() noexcept {
    if (!EnsureCurrent()) {
        return;
    }

    const MessageLogListing* listing = Listing();
    if (listing == nullptr) {
        return;
    }

    for (usize row = 0; row < visible_.Size(); ++row) {
        if (messages_->IsSelected(KeyOf(row)) && CanOpenMessage(*listing, visible_[row])) {
            OpenMessage(visible_[row]);
            return;
        }
    }
}

void MessageLogListView::OpenMessage(usize message, bool isDoubleClick) noexcept {
    MessageLogListing* listing = Listing();
    if (listing == nullptr || !IsCurrent() || message >= listing->Count()) {
        return;
    }

    if (listing->CanOpen(message)) {
        if (isDoubleClick) {
            listing->OpenDoubleClicked(message);
        } else {
            listing->Open(message);
        }

        return;
    }

    const MessageLogLocation location = listing->At(message).location;
    if (!location.HasPath()) {
        return;
    }

    if (sourceCode_ == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The Message Log cannot open {Path} because source code access is not "
                     "available in this run",
                     location.path);
        return;
    }

    // 실패는 서비스가 Warning과 알림으로 알린다.
    (void)sourceCode_->OpenFileAtLine(location.path, location.line, location.column);
}

Result<SharedPtr<ui::Element>> MessageLogListView::MakeShowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *show_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    MessageLogListView* self = this;
    ui::MenuBuilder menu(context.Value(), show_.Get());
    const auto severity = [self](MessageLogSeverity value) noexcept -> ui::MenuAction {
        return {.execute = Delegate<void()>::CreateLambda([self, value]() noexcept {
                    self->SetSeverityShown(value, !self->IsSeverityShown(value));
                }),
                .isChecked = Delegate<bool()>::CreateLambda(
                    [self, value]() noexcept { return self->IsSeverityShown(value); }),
                .check = ui::MenuCheckKind::Check};
    };
    menu.AddEntry(Text(MessageLogErrorsText), severity(MessageLogSeverity::Error));
    menu.AddEntry(Text(MessageLogWarningsText), severity(MessageLogSeverity::Warning));
    menu.AddEntry(Text(MessageLogInfoText), severity(MessageLogSeverity::Info));
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> MessageLogListView::MakeRowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    MessageLogListView* self = this;
    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    menu.AddEntry(
        Text(ui::CommonText::Copy),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->CopySelected(); }),
         .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
             return self->IsCurrent() && !self->messages_->SelectedKeys().IsEmpty();
         })});
    MessageLogListing* listing = Listing();
    Array<usize> selected(allocator_);
    const bool hasSelected = SelectedMessages(selected) && !selected.IsEmpty();
    // 열 수 있는 것이 없으면 꺼진 항목이 첫 메시지의 이름을 쓴다.
    Text openLabel = listing != nullptr && hasSelected ? listing->OpenLabel(selected[0]) : Text();
    for (usize at = 0; listing != nullptr && hasSelected && at < selected.Size(); ++at) {
        // OpenSelected가 여는 메시지다.
        if (CanOpenMessage(*listing, selected[at])) {
            openLabel = listing->OpenLabel(selected[at]);
            break;
        }
    }

    menu.AddEntry(
        openLabel.IsValid() ? Move(openLabel) : Text(MessageLogOpenSourceText),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->OpenSelected(); }),
         .canExecute = Delegate<bool()>::CreateLambda(
             [self]() noexcept { return self->CanOpenSelected(); })});
    // listing 항목(예: Retire ID)은 고른 메시지가 있을 때 뒤에 단다(d3-D1).
    if (listing != nullptr && hasSelected) {
        listing->AddRowMenuEntries(menu, selected.View());
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void MessageLogListView::ShowStatus(const Text& status, const Text& toolTip) noexcept {
    if (status.IsValid() && !status.IsEmpty()) {
        auto bound = ui::BindPlainLabel(*status_, shaper_, status, ui::NormalFontSize);
        if (bound) {
            bound = ui::SetTextToolTip(*status_, allocator_, shaper_, toolTip);
        }

        if (!bound) {
            Log::Warning(LogEditorFramework, "The Message Log status could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }

        status_->SetVisibility(ui::Visibility::Visible);
    } else {
        // 자리는 둔다(CLEAR가 오른쪽 끝에 있게).
        status_->SetVisibility(ui::Visibility::Hidden);
    }

    const MessageLogListing* listing = Listing();
    const bool clears = listing != nullptr && listing->AllowsClear();
    clear_->SetVisibility(clears ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    clear_->SetEnabled(clears && listing->Count() != 0);
    // 거르기도 상태 글도 비우기도 없으면 줄이 없다.
    const bool used = show_ || clears || status_->GetVisibility() != ui::Visibility::Hidden;
    bar_->SetVisibility(used ? ui::Visibility::SelfHitTestInvisible : ui::Visibility::Collapsed);
}

void MessageLogListView::Rebuild() noexcept {
    visible_.Clear();
    sourceVersion_ = source_ != nullptr ? source_->Version() : 0;
    const MessageLogListing* listing = Listing();
    if (listing != nullptr) {
        for (usize index = 0; index < listing->Count(); ++index) {
            if (!IsSeverityShown(listing->At(index).severity)) {
                continue;
            }

            if (auto added = visible_.TryPushBack(index); !added) {
                Log::Warning(LogEditorFramework,
                             "The Message Log could not list every message ({Error})",
                             ErrorCodeName(added.Error()));
                break;
            }
        }

        listingVersion_ = listing->Version();
    }

    messages_->ClearSelection();
    messages_->Refresh();
    // 상태 글은 listing이 줄 때만 보인다.
    ShowStatus(listing != nullptr ? listing->StatusText() : Text(),
               listing != nullptr ? listing->StatusToolTip() : Text());
    const bool empty =
        empty_ && visible_.IsEmpty() && (listing == nullptr || listing->ShowsEmptyText());
    if (empty_) {
        empty_->SetVisibility(empty ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    }

    messages_->SetVisibility(empty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    InvalidateLayout();
}

uint64 MessageLogListView::MessageKeyAt(Vec2 window) const noexcept {
    for (usize at = 0; at < messages_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<MessageLogMessageRow>(messages_->ChildAt(at));
        if (row && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return 0;
}

Vec2 MessageLogListView::ComputeDesiredSize(float) const noexcept {
    return frame_ ? frame_->GetDesiredSize() : Vec2{};
}

Result<void> MessageLogListView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    auto arranged = frame_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    if (arranged) {
        arranged = rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
    }

    return arranged;
}

ui::KeyReply MessageLogListView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (event.type == input::InputEventType::KeyDown) {
        (void)EnsureCurrent();
        const bool command = (key.chord.control || key.chord.super) && !key.chord.alt;
        if (command && event.key == input::Key::C) {
            CopySelected();
            return ui::KeyReply::Handled();
        }

        if (event.key == input::Key::Enter && !key.chord.control && !key.chord.alt &&
            CanOpenSelected()) {
            OpenSelected();
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply MessageLogListView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 메시지 목록 위 오른쪽 누름을 놓으면 행 메뉴다(ListView는 왼쪽 누름만 받는다). 누른 행이
    // 골라져 있지 않으면 그것만 고른다(UE).
    if (!initialized_ || event.button != input::MouseButton::Right ||
        event.type != ui::PointerEventType::Up ||
        messages_->GetVisibility() == ui::Visibility::Collapsed ||
        !messages_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    const uint64 key = MessageKeyAt(event.position);
    if (key == 0) {
        return Element::OnPointerEvent(event);
    }

    // 낡은 행을 눌렀으면 다시 짓기만 한다(누른 행은 이미 다른 메시지일 수 있다).
    if (!EnsureCurrent()) {
        return {.handled = true};
    }

    if (!messages_->IsSelected(key)) {
        messages_->ClearSelection();
        if (auto selected = messages_->SetItemSelection(key, true); !selected) {
            Log::Warning(LogEditorFramework,
                         "The Message Log could not select the pressed message ({Error})",
                         ErrorCodeName(selected.Error()));
        }
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        if (auto opened = rowMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                           ui::FocusCause::Pointer);
            !opened) {
            Log::Warning(LogEditorFramework, "The Message Log menu could not open ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor
