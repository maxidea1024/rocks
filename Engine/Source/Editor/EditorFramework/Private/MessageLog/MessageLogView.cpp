#include "MessageLogView.h"

#include "MessageLogCategorySource.h"
#include "MessageLogMessageRow.h"
#include "MessageLogMessageSource.h"
#include "MessageLogCategoryRow.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 범주 목록 몫이다(UE SMessageLog.cpp 41·56행 — 0.28 : 0.72).
constexpr float MessageLogCategoryShare = 0.28f;
// 갱신 간격이다(초 — Output Log와 같은 꼴의 타이머).
constexpr double MessageLogRefreshSeconds = 0.2;
// 위 줄·머리 글 여백과 칸 간격이다(Output Log 위 줄과 같은 꼴).
constexpr Vec4 MessageLogBarPadding{4, 4, 4, 4};
constexpr float MessageLogBarGap = 8.0f;
constexpr float MessageLogShowIconGap = 4.0f;

constexpr TextLiteral MessageLogCategoryText =
    Loc("Shell.MessageLog.Category", "Category", {.note = "Heading of the message log list."});
constexpr TextLiteral MessageLogShowText =
    Loc("Shell.MessageLog.Show", "Show", {.note = "Menu button that filters messages by type."});
constexpr TextLiteral MessageLogShowToolTipText =
    Loc("Shell.MessageLog.ShowToolTip", "Only show messages of the selected types");
constexpr TextLiteral MessageLogErrorsText = Loc("Shell.MessageLog.Errors", "Errors");
constexpr TextLiteral MessageLogWarningsText = Loc("Shell.MessageLog.Warnings", "Warnings");
constexpr TextLiteral MessageLogInfoText = Loc("Shell.MessageLog.Info", "Info");
constexpr TextLiteral MessageLogCopyText = Loc("Shell.MessageLog.Copy", "Copy");
constexpr TextLiteral MessageLogOpenSourceText = Loc("Shell.MessageLog.OpenSource", "Open Source");
constexpr TextLiteral MessageLogEmptyText =
    Loc("Shell.MessageLog.Empty", "No message logs are registered.");

ui::StackSlot MessageLogPaddedSlot() noexcept {
    return {.before = MessageLogBarPadding.y,
            .after = MessageLogBarPadding.w,
            .crossBefore = MessageLogBarPadding.x,
            .crossAfter = MessageLogBarPadding.z};
}

// 메시지의 위치를 열 수 있는지다(listing이 여는 물체·에셋이거나 파일).
bool CanOpenMessage(const MessageLogListing& listing, usize message) noexcept {
    return listing.CanOpen(message) || listing.At(message).location.HasPath();
}

} // namespace

MessageLogView::MessageLogView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               MessageLogRegistry& registry, SourceCodeAccess* sourceCode,
                               ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), registry_(registry),
      sourceCode_(sourceCode), platform_(platform), categoryNames_(allocator), visible_(allocator) {
}

MessageLogView::~MessageLogView() noexcept = default;

Result<void> MessageLogView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto categorySource = SharedPtr<MessageLogCategorySource>::TryMake(allocator_, *this);
    auto messageSource = SharedPtr<MessageLogMessageSource>::TryMake(allocator_, *this);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto rowMenu = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!categorySource || !messageSource || !splitter || !rowMenu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    categorySource_ = categorySource.Value();
    messageSource_ = messageSource.Value();
    splitter_ = splitter.Value();
    rowMenu_ = rowMenu.Value();
    splitter_->SetOrientation(ui::StackDirection::Horizontal);
    Result<void> built = BuildLeft(*splitter_);
    if (built) {
        built = BuildRight(*splitter_);
    }

    if (built) {
        built = TryAddChild(splitter_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (!built) {
        return built;
    }

    rowMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &MessageLogView::MakeRowMenu));
    MessageLogView* self = this;
    // 행이 바탕을 스스로 칠한다. 목록은 글자색만 준다.
    categories_->SetRowPainting(ui::ListRowPainting::TextColor);
    messages_->SetRowPainting(ui::ListRowPainting::TextColor);
    categories_->SetSelectionMode(ui::ListSelectionMode::Single);
    categories_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            // 낡은 범주 목록의 index는 다른 listing일 수 있다 — 다시 지은 쪽이 고른다.
            if (self->selectingCategory_ || !self->EnsureCurrent()) {
                return;
            }

            const Optional<uint64> key = self->categories_->SelectedKey();
            const usize index = key ? IndexOf(*key) : NoListing;
            if (index != NoListing && index != self->selectedListing_) {
                (void)self->SelectListing(index);
            }
        }));
    messages_->SetSelectionMode(ui::ListSelectionMode::Multi);
    // 두 번 누르기는 고른 뒤 알린다(ListView) — 그 메시지의 원천을 연다.
    messages_->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
            const usize row = IndexOf(key);
            if (self->EnsureCurrent() && row < self->VisibleCount()) {
                self->OpenMessageSource(self->VisibleMessage(row));
            }
        }));
    initialized_ = true;
    // 범주 다시 짓기가 첫 listing을 고르고 메시지 목록을 짓는다.
    RebuildCategories();
    usize requested = 0;
    if (registry_.TakeShowRequest(requested)) {
        (void)SelectListing(requested);
    }

    return Result<void>::Success();
}

Result<void> MessageLogView::BuildLeft(ui::Splitter& splitter) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto heading =
        ui::MakePlainLabel(allocator_, shaper_, MessageLogCategoryText, ui::NormalFontSize);
    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, categorySource_.ToSharedRef());
    if (!stack || !heading || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    heading.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::ForegroundHeader));
    categories_ = list.Value();
    Result<void> built = categories_->SetRowHeight(MessageLogCategoryRowHeight);
    if (built) {
        built = stack.Value()->TryAddSlot(heading.Value(), MessageLogPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(categories_, ui::Fill(1));
    }

    if (built) {
        built = splitter.AddSlot(stack.Value(), {.value = MessageLogCategoryShare});
    }

    return built;
}

Result<void> MessageLogView::BuildRight(ui::Splitter& splitter) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto show = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    auto showContent = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto showIcon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto showLabel =
        ui::MakePlainLabel(allocator_, shaper_, MessageLogShowText, ui::NormalFontSize);
    auto status = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, MessageLogEmptyText, ui::NormalFontSize);
    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, messageSource_.ToSharedRef());
    if (!stack || !bar || !show || !showContent || !showIcon || !showLabel || !status || !hint ||
        !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    show_ = show.Value();
    status_ = status.Value();
    emptyHint_ = hint.Value();
    messages_ = list.Value();
    showIcon.Value()->SetDesiredSize(ui::icons::Icon16);
    showIcon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    showLabel.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    status_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    status_->SetClipToBounds(true);
    status_->SetVisibility(ui::Visibility::Collapsed);
    emptyHint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    emptyHint_->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = showIcon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Filter, ui::icons::Icon16, ui::ThemeSlot::Foreground));
    if (built) {
        built = showContent.Value()->TryAddSlot(showIcon.Value(),
                                                {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = showContent.Value()->TryAddSlot(
            showLabel.Value(),
            {.before = MessageLogShowIconGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = show_->Construct({.content = showContent.Value(),
                                  .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                      this, &MessageLogView::MakeShowMenu)});
    }

    if (built) {
        built = show_->SetThemeStyle(ui::SimpleLabelButtonStyleName, ui::SimpleLabelButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*show_, allocator_, shaper_, Text(MessageLogShowToolTipText));
    }

    if (built) {
        built = bar.Value()->TryAddSlot(show_, {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(status_, {.rule = ui::StackSizeRule::Fill,
                                                  .before = MessageLogBarGap,
                                                  .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = messages_->SetRowHeight(MessageLogMessageRowHeight);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(bar.Value(), MessageLogPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(emptyHint_, MessageLogPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(messages_, ui::Fill(1));
    }

    if (built) {
        built = splitter.AddSlot(stack.Value(), {.value = 1 - MessageLogCategoryShare});
    }

    return built;
}

void MessageLogView::Refresh() noexcept {
    if (!initialized_) {
        return;
    }

    if (registry_.Version() != registryVersion_) {
        RebuildCategories();
    }

    usize requested = 0;
    if (registry_.TakeShowRequest(requested)) {
        (void)SelectListing(requested);
        return;
    }

    const MessageLogListing* listing = SelectedListingObject();
    if (listing != nullptr && listing->Version() != listingVersion_) {
        RebuildMessages();
    }
}

bool MessageLogView::IsCurrent() const noexcept {
    if (!initialized_ || registry_.Version() != registryVersion_) {
        return false;
    }

    const MessageLogListing* listing = SelectedListingObject();
    return listing == nullptr || listing->Version() == listingVersion_;
}

bool MessageLogView::EnsureCurrent() noexcept {
    if (IsCurrent()) {
        return true;
    }

    Refresh();
    return false;
}

Result<void> MessageLogView::SelectListing(usize index) noexcept {
    if (initialized_ && registry_.Version() != registryVersion_) {
        RebuildCategories();
    }

    if (index >= registry_.Count() || index >= categoryNames_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    selectedListing_ = index;
    selectingCategory_ = true;
    categories_->ClearSelection();
    auto selected = categories_->SetItemSelection(KeyOf(index), true);
    selectingCategory_ = false;
    if (!selected) {
        Log::Warning(LogEditorFramework, "The Message Log category could not be selected ({Error})",
                     ErrorCodeName(selected.Error()));
    }

    RebuildMessages();
    return Result<void>::Success();
}

bool MessageLogView::IsSeverityShown(MessageLogSeverity severity) const noexcept {
    switch (severity) {
    case MessageLogSeverity::Error:
        return showErrors_;
    case MessageLogSeverity::Warning:
        return showWarnings_;
    case MessageLogSeverity::Info:
        return showInfo_;
    }
}

void MessageLogView::SetSeverityShown(MessageLogSeverity severity, bool shown) noexcept {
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

    RebuildMessages();
}

usize MessageLogView::CategoryCount() const noexcept {
    return categoryNames_.Size();
}

const Text& MessageLogView::CategoryName(usize index) const noexcept {
    return categoryNames_[index];
}

Result<void> MessageLogView::SelectedMessages(Array<usize>& out) const noexcept {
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

Result<void> MessageLogView::SelectRow(usize row) noexcept {
    if (row >= visible_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    messages_->ClearSelection();
    return messages_->SetItemSelection(KeyOf(row), true);
}

Result<void> MessageLogView::SelectedText(String& out) const noexcept {
    out.Clear();
    const MessageLogListing* listing = SelectedListingObject();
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

void MessageLogView::CopySelected() noexcept {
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

bool MessageLogView::CanOpenSelectedSource() const noexcept {
    const MessageLogListing* listing = SelectedListingObject();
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

void MessageLogView::OpenSelectedSource() noexcept {
    if (!EnsureCurrent()) {
        return;
    }

    const MessageLogListing* listing = SelectedListingObject();
    if (listing == nullptr) {
        return;
    }

    for (usize row = 0; row < visible_.Size(); ++row) {
        if (messages_->IsSelected(KeyOf(row)) && CanOpenMessage(*listing, visible_[row])) {
            OpenMessageSource(visible_[row]);
            return;
        }
    }
}

void MessageLogView::OpenMessageSource(usize message) noexcept {
    MessageLogListing* listing = SelectedListingObject();
    if (listing == nullptr || !IsCurrent() || message >= listing->Count()) {
        return;
    }

    if (listing->CanOpen(message)) {
        listing->Open(message);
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

MessageLogListing* MessageLogView::SelectedListingObject() const noexcept {
    return selectedListing_ < registry_.Count() ? &registry_.ListingAt(selectedListing_) : nullptr;
}

Result<SharedPtr<ui::Element>> MessageLogView::MakeShowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *show_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    MessageLogView* self = this;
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

Result<SharedPtr<ui::Element>> MessageLogView::MakeRowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    MessageLogView* self = this;
    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    menu.AddEntry(
        Text(MessageLogCopyText),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->CopySelected(); }),
         .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
             return self->IsCurrent() && !self->messages_->SelectedKeys().IsEmpty();
         })});
    MessageLogListing* listing = SelectedListingObject();
    Text openLabel = listing != nullptr ? listing->OpenLabel() : Text();
    menu.AddEntry(openLabel.IsValid() ? Move(openLabel) : Text(MessageLogOpenSourceText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->OpenSelectedSource(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->CanOpenSelectedSource(); })});
    // listing 항목(예: Retire ID)은 고른 메시지가 있을 때 뒤에 단다(d3-D1).
    Array<usize> selected(allocator_);
    if (listing != nullptr && SelectedMessages(selected) && !selected.IsEmpty()) {
        listing->AddRowMenuEntries(menu, selected.View());
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void MessageLogView::RebuildCategories() noexcept {
    // 고른 listing은 등록 번호로만 잇는다(앞 항목이 빠지면 index와 Count가 함께 준다 — d3 리뷰
    // S1).
    const uint32 selectedSerial = selectedSerial_;
    categoryNames_.Clear();
    for (usize index = 0; index < registry_.Count(); ++index) {
        if (auto added = categoryNames_.TryPushBack(registry_.NameAt(index).Clone()); !added) {
            Log::Warning(LogEditorFramework,
                         "The Message Log categories could not be listed ({Error})",
                         ErrorCodeName(added.Error()));
            categoryNames_.Clear();
            break;
        }
    }

    registryVersion_ = registry_.Version();
    categories_->Refresh();
    usize kept = NoListing;
    for (usize index = 0; index < categoryNames_.Size(); ++index) {
        if (selectedSerial != 0 && registry_.SerialAt(index) == selectedSerial) {
            kept = index;
            break;
        }
    }

    if (kept == NoListing && !categoryNames_.IsEmpty()) {
        kept = 0;
    }

    selectedListing_ = kept;
    if (kept != NoListing) {
        selectingCategory_ = true;
        categories_->ClearSelection();
        (void)categories_->SetItemSelection(KeyOf(kept), true);
        selectingCategory_ = false;
    }

    // 등록부가 바뀌면 메시지 목록도 다시 짓는다(보이는 행이 지금 등록부와 맞는다 — d3 리뷰 M1).
    RebuildMessages();
}

void MessageLogView::RebuildMessages() noexcept {
    // 범주가 낡았으면 그쪽이 다시 지으면서 여기로 돌아온다(index가 지금 등록부의 것이 된다).
    if (registry_.Version() != registryVersion_) {
        RebuildCategories();
        return;
    }

    visible_.Clear();
    const MessageLogListing* listing = SelectedListingObject();
    selectedSerial_ = listing != nullptr ? registry_.SerialAt(selectedListing_) : 0;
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
    const Text statusText = listing != nullptr ? listing->StatusText() : Text();
    if (statusText.IsValid()) {
        if (auto bound = ui::BindPlainLabel(*status_, shaper_, statusText, ui::NormalFontSize);
            !bound) {
            Log::Warning(LogEditorFramework, "The Message Log status could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }

        status_->SetVisibility(ui::Visibility::Visible);
    } else {
        status_->SetVisibility(ui::Visibility::Collapsed);
    }

    const bool empty = registry_.Count() == 0;
    emptyHint_->SetVisibility(empty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    messages_->SetVisibility(empty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    InvalidateLayout();
}

uint64 MessageLogView::MessageKeyAt(Vec2 window) const noexcept {
    for (usize at = 0; at < messages_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<MessageLogMessageRow>(messages_->ChildAt(at));
        if (row && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return 0;
}

Vec2 MessageLogView::ComputeDesiredSize(float) const noexcept {
    return splitter_ ? splitter_->GetDesiredSize() : Vec2{};
}

Result<void> MessageLogView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    auto arranged = splitter_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    if (arranged) {
        arranged = rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
    }

    return arranged;
}

ui::KeyReply MessageLogView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (event.type == input::InputEventType::KeyDown) {
        (void)EnsureCurrent();
        const bool command = (key.chord.control || key.chord.super) && !key.chord.alt;
        if (command && event.key == input::Key::C) {
            CopySelected();
            return ui::KeyReply::Handled();
        }

        if (event.key == input::Key::Enter && !key.chord.control && !key.chord.alt &&
            CanOpenSelectedSource()) {
            OpenSelectedSource();
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply MessageLogView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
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

void MessageLogView::OnUiHostServicesChanged() noexcept {
    timer_.Reset();
    Element::OnUiHostServicesChanged();
    ui::Application* app = ui::Application::Find(*this);
    SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (!app || self.Get() != this) {
        return;
    }

    auto timer = app->StartTimer(self, MessageLogRefreshSeconds,
                                 Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogEditorFramework, "The Message Log refresh timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

} // namespace rocks::editor
