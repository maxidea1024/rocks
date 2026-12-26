#include "TranslationPanel.h"

#include "TranslationEditing.h"
#include "TranslationEditorLog.h"
#include "TranslationListView.h"
#include "TranslationPanelText.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <TextCatalog/CultureNames.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float PanelBarPadding = 6.0f;
constexpr float PanelBarGap = 8.0f;
constexpr float CultureComboWidth = 180.0f;
constexpr float AreaComboWidth = 160.0f;
constexpr float SearchMinWidth = 120.0f;
constexpr float NoticePadding = 24.0f;
constexpr float ListShare = 0.55f;
constexpr float DetailsShare = 0.45f;
constexpr float MinPartHeight = 80.0f;

constexpr usize BodyPage = 0;
constexpr usize NoticePage = 1;

constexpr TextLiteral AllAreasText = Loc("TranslationEditor.Area.All", "All Areas");
constexpr TextLiteral UnknownProblemText =
    Loc("TranslationEditor.Problem.Unknown", "Not saved. See the output log for the reason.");

// 도구 줄과 탭 줄의 안쪽 여백이 있는 틀이다.
Result<SharedPtr<ui::Element>> WrapBarRow(Allocator& allocator,
                                          SharedPtr<ui::HorizontalStack> row) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
    }

    Result<void> built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    if (built) {
        built = frame.Value()->SetPadding(
            {PanelBarPadding, PanelBarPadding, PanelBarPadding, PanelBarPadding});
    }

    if (built) {
        built = frame.Value()->TryAddChild(row);
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(frame.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

// 폭을 고정한 콤보 자리다. 언어를 바꿔도 도구 줄이 움직이지 않는다.
Result<SharedPtr<ui::SizeBox>> BoxOfWidth(Allocator& allocator, SharedPtr<ui::Element> content,
                                          float width) noexcept {
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return box;
    }

    Result<void> built = box.Value()->SetWidthOverride(width);
    if (built) {
        built = box.Value()->TryAddChild(content);
    }

    return built ? Move(box) : Result<SharedPtr<ui::SizeBox>>::Failure(built.Error());
}

} // namespace

TranslationPanel::TranslationPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                   ui::Platform platform, TranslationEditing& editing) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      editing_(editing), engineDirectory_(allocator), projectDirectory_(allocator),
      preferredCulture_(allocator) {
}

TranslationPanel::~TranslationPanel() noexcept = default;

Result<void> TranslationPanel::Initialize(const Args& args) noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> built = engineDirectory_.TryAssign(args.engineDirectory);
    if (built) {
        built = projectDirectory_.TryAssign(args.projectDirectory);
    }

    if (built) {
        built = preferredCulture_.TryAssign(args.preferredCulture);
    }

    if (!built) {
        return built;
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto bar = MakeToolBar();
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    auto tabs = MakeTabRow();
    if (!tabs) {
        return Result<void>::Failure(tabs.Error());
    }

    auto body = MakeBody();
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    built = stack.Value()->TryAddSlot(bar.Value(), {});
    if (built) {
        built = stack.Value()->TryAddSlot(tabs.Value(), {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(body.Value(), ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(stack.Value());
    }

    if (!built) {
        return built;
    }

    stack_ = stack.Value();
    Reload();
    list_->RevealSelected();
    return Result<void>::Success();
}

Result<SharedPtr<ui::ActionButton>>
TranslationPanel::MakeButton(TextLiteral text, TextLiteral toolTip, ui::VectorImageKey icon,
                             Delegate<void()>&& onClicked) noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return button;
    }

    Result<void> built = button.Value()->Initialize({.kind = ui::ActionButtonKind::Simple,
                                                     .text = Text(text),
                                                     .icon = icon,
                                                     .onClicked = Move(onClicked)});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, Text(toolTip));
    }

    return built ? Move(button) : Result<SharedPtr<ui::ActionButton>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> TranslationPanel::MakeToolBar() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto cultures = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto areas = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto progress = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!row || !cultures || !areas || !search || !progress) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    cultures_ = cultures.Value();
    areas_ = areas.Value();
    search_ = search.Value();
    progress_ = progress.Value();
    progress_->SetVisibility(ui::Visibility::HitTestInvisible);

    TranslationPanel* self = this;
    Result<void> built = cultures_->Initialize(
        {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 if (cause != ui::SelectionCause::Direct && index >= 0) {
                     self->OpenCulture(static_cast<usize>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [self](usize index) noexcept { return self->CultureLabel(index); }),
         .emptyText = Text(Loc("TranslationEditor.Language.None", "No Languages"))});
    if (built) {
        built = areas_->Initialize(
            {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [self](int32 index, StringView area, ui::SelectionCause cause) noexcept {
                     if (cause == ui::SelectionCause::Direct || index < 0) {
                         return;
                     }

                     if (auto set = self->editing_.SetArea(area); !set) {
                         self->WarnFailure("filtered by area", set.Error());
                     }

                     self->Refresh();
                 }),
             .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
                 [self](usize index) noexcept { return self->AreaLabel(index); }),
             .emptyText = Text(AllAreasText)});
    }

    if (built) {
        built =
            search_->Initialize({.hint = Text(Loc("TranslationEditor.Search.Hint", "Search Texts")),
                                 .text = editing_.Search(),
                                 .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                     [self](StringView text) noexcept { self->Search(text); })});
    }

    if (built) {
        built = ui::SetTextToolTip(*cultures_, allocator_, shaper_,
                                   Text(Loc("TranslationEditor.Language.ToolTip",
                                            "Choose the language to translate into.")));
    }

    if (built) {
        built = ui::SetTextToolTip(
            *areas_, allocator_, shaper_,
            Text(Loc("TranslationEditor.Area.ToolTip", "Show the texts of one area only.")));
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    auto reload = MakeButton(
        Loc("TranslationEditor.Command.Reload", "Reload"),
        Loc("TranslationEditor.Command.ReloadToolTip",
            "Reads the text files again. Changes that are not saved are kept."),
        ui::icons::Refresh, Delegate<void()>::CreateLambda([self]() noexcept { self->Reload(); }));
    auto saveAll = MakeButton(
        Loc("TranslationEditor.Command.SaveAll", "Save All"),
        Loc("TranslationEditor.Command.SaveAllToolTip",
            "Writes every translation of this language that is not saved."),
        ui::icons::Save, Delegate<void()>::CreateLambda([self]() noexcept { self->SaveAll(); }));
    auto cultureBox = BoxOfWidth(allocator_, cultures_, CultureComboWidth);
    auto areaBox = BoxOfWidth(allocator_, areas_, AreaComboWidth);
    if (!reload || !saveAll || !cultureBox || !areaBox) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    reload_ = reload.Value();
    saveAll_ = saveAll.Value();
    const ui::StackSlot part{.after = PanelBarGap, .alignment = ui::StackAlignment::Center};
    ui::StackSlot searchSlot = ui::Fill(1);
    searchSlot.minSize = SearchMinWidth;
    searchSlot.after = PanelBarGap;
    searchSlot.alignment = ui::StackAlignment::Center;
    built = row.Value()->TryAddSlot(cultureBox.Value(), part);
    if (built) {
        built = row.Value()->TryAddSlot(progress_, part);
    }

    if (built) {
        built = row.Value()->TryAddSlot(areaBox.Value(), part);
    }

    if (built) {
        built = row.Value()->TryAddSlot(search_, searchSlot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(reload_, part);
    }

    if (built) {
        built = row.Value()->TryAddSlot(saveAll_, {.alignment = ui::StackAlignment::Center});
    }

    return built ? WrapBarRow(allocator_, row.Value()) : Made::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> TranslationPanel::MakeTabRow() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto tabs = SharedPtr<ui::SegmentedControl>::TryMake(allocator_, allocator_, shaper_);
    auto status = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!row || !tabs || !status) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    tabs_ = tabs.Value();
    status_ = status.Value();
    status_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    status_->SetClipToBounds(true);
    ui::SegmentOption options[TranslationTabCount];
    for (usize index = 0; index < TranslationTabCount; ++index) {
        options[index].value = index;
        options[index].text = TranslationTabText(static_cast<TranslationTab>(index), 0);
    }

    const uint64 initial[] = {static_cast<uint64>(editing_.Tab())};
    Result<void> built = tabs_->Initialize({.options = options, .initial = initial});
    if (built) {
        built = ui::EnableEllipsis(*status_, allocator_, shaper_, ui::NormalFontSize);
    }

    if (built) {
        built = row.Value()->TryAddSlot(tabs_, {.after = PanelBarGap});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Center;
        built = row.Value()->TryAddSlot(status_, slot);
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    TranslationPanel* self = this;
    tabs_->SetOnValueChanged(
        ui::SegmentedControl::ValueHandler::CreateLambda([self](uint64 value) noexcept {
            if (auto set = self->editing_.SetTab(static_cast<TranslationTab>(value)); !set) {
                self->WarnFailure("filtered by state", set.Error());
            }

            self->Refresh();
        }));
    return WrapBarRow(allocator_, row.Value());
}

Result<SharedPtr<ui::Element>> TranslationPanel::MakeBody() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto body = SharedPtr<ui::Switcher>::TryMake(allocator_, allocator_);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto notice = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<TranslationListView>::TryMake(allocator_, allocator_, shaper_, platform_,
                                                        editing_);
    auto details = SharedPtr<TranslationDetailsView>::TryMake(allocator_, allocator_, shaper_,
                                                              platform_, editing_);
    if (!body || !splitter || !frame || !notice || !list || !details) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    body_ = body.Value();
    notice_ = notice.Value();
    list_ = list.Value();
    details_ = details.Value();
    splitter.Value()->SetOrientation(ui::StackDirection::Vertical);
    Result<void> built = list_->Initialize(
        TranslationListView::SelectHandler::CreateRaw(this, &TranslationPanel::SelectRow));
    if (built) {
        built = details_->Initialize(
            {.onCommand = Delegate<void(TranslationDetailsCommand)>::CreateRaw(
                 this, &TranslationPanel::Execute),
             .onDraftChanged = Delegate<void()>::CreateRaw(this, &TranslationPanel::ShowDraft)});
    }

    if (built) {
        built = splitter.Value()->AddSlot(list_, {.value = ListShare, .minSize = MinPartHeight});
    }

    if (built) {
        built =
            splitter.Value()->AddSlot(details_, {.value = DetailsShare, .minSize = MinPartHeight});
    }

    if (built) {
        built = notice_->SetWrapping(0, text::TextAlignment::Left);
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built =
            frame.Value()->SetPadding({NoticePadding, NoticePadding, NoticePadding, NoticePadding});
    }

    if (built) {
        built = frame.Value()->TryAddChild(notice_);
    }

    if (built) {
        built = body_->TryAddChild(splitter.Value());
    }

    if (built) {
        built = body_->TryAddChild(frame.Value());
    }

    return built ? Made::Success(body_) : Made::Failure(built.Error());
}

Text TranslationPanel::CultureLabel(usize index) const noexcept {
    const Span<const CultureTag> cultures = editing_.Workspace().Cultures();
    if (index >= cultures.Size()) {
        return Text();
    }

    auto shown = CultureTag::Parse(CurrentTextContext().Culture());
    if (shown) {
        if (auto name = CultureOptionName(cultures[index], shown.Value()); name) {
            return Text::FromValue(name.Value().View());
        }
    }

    // 이름 데이터에 없는 언어는 태그로 보인다.
    return Text::FromValue(cultures[index].View());
}

Text TranslationPanel::AreaLabel(usize index) const noexcept {
    const Span<const String> areas = editing_.Workspace().Areas();
    return index == 0 || index > areas.Size() ? Text(AllAreasText)
                                              : Text::FromValue(areas[index - 1].View());
}

void TranslationPanel::WarnFailure(StringView action, ErrorCode error) const noexcept {
    Log::Warning(LogTranslationEditor, "The texts could not be {Action} ({Error})", action,
                 ErrorCodeName(error));
}

void TranslationPanel::Reload() noexcept {
    // 언어 폴더가 생기거나 없어졌을 수 있으므로 처음부터 다시 연다. 연 언어와 고른 행은 남는다.
    const auto started =
        editing_.Start(engineDirectory_.View(), projectDirectory_.View(), preferredCulture_.View());
    failed_ = !started;
    if (!started) {
        WarnFailure("read", started.Error());
    }

    SetStatus(Text());
    Refresh();
}

void TranslationPanel::OpenCulture(usize index) noexcept {
    const Span<const CultureTag> cultures = editing_.Workspace().Cultures();
    if (index >= cultures.Size() || cultures[index] == editing_.Workspace().Culture()) {
        return;
    }

    // 여는 동안 목록이 바뀌므로 태그를 복사한다.
    const CultureTag culture = cultures[index];
    const auto opened = editing_.OpenCulture(culture);
    failed_ = !opened;
    if (!opened) {
        WarnFailure("read", opened.Error());
    }

    SetStatus(Text());
    Refresh();
    list_->RevealSelected();
}

void TranslationPanel::Search(StringView text) noexcept {
    const auto searched = editing_.SetSearch(text);
    const bool invalid = !searched && searched.Error() == ErrorCode::InvalidArgument;
    if (!searched && !invalid) {
        WarnFailure("searched", searched.Error());
    }

    (void)search_->Box()->SetError(
        invalid ? Text(Loc("TranslationEditor.Search.Invalid",
                           "This search expression is not complete. The list shows the results of "
                           "the previous one."))
                : Text());
    if (searched) {
        Refresh();
    }
}

void TranslationPanel::SelectRow(usize row) noexcept {
    const usize shown = editing_.Shown().Size();
    if (auto selected = editing_.Select(row); !selected) {
        WarnFailure("selected", selected.Error());
    }

    SetStatus(Text());
    // 저장해서 거르기에 맞지 않게 된 행은 고름이 옮겨지면 목록에서 빠진다.
    if (editing_.Shown().Size() != shown) {
        list_->RefreshShown();
    }

    details_->Refresh(Text());
}

void TranslationPanel::ShowDraft() noexcept {
    list_->RefreshRow(editing_.SelectedRow());
    UpdateCounts();
}

void TranslationPanel::Execute(TranslationDetailsCommand command) noexcept {
    if (editing_.SelectedRow() == IndexNone) {
        return;
    }

    switch (command) {
    case TranslationDetailsCommand::Save:
        Save(TranslationReview::Translated, false);
        break;
    case TranslationDetailsCommand::SaveAndNext:
        Save(TranslationReview::Translated, true);
        break;
    case TranslationDetailsCommand::SaveAsReviewed:
        Save(TranslationReview::Reviewed, false);
        break;
    case TranslationDetailsCommand::Revert:
        editing_.RevertDraft(editing_.SelectedRow());
        details_->Refresh(Text());
        ShowDraft();
        break;
    case TranslationDetailsCommand::Clear:
        AskToClear();
        break;
    }
}

void TranslationPanel::Save(TranslationReview review, bool next) noexcept {
    const bool saved = ShowWriteResult(editing_.Save(editing_.SelectedRow(), review));
    if (!saved || !next) {
        return;
    }

    // 저장한 행은 고름이 옮겨질 때까지 목록에 남아 있으므로 그다음 행이 다음 할 일이다.
    const usize following = editing_.NextShown();
    if (following == IndexNone) {
        SetStatus(Text(Loc("TranslationEditor.Status.SavedLast",
                           "Saved. This is the last text in the list.")));
        return;
    }

    SelectRow(following);
    list_->Refresh();
    list_->RevealSelected();
    SetStatus(Text(Loc("TranslationEditor.Status.Saved", "Saved.")));
}

bool TranslationPanel::ShowWriteResult(const Result<TranslationWriteResult>& written) noexcept {
    if (!written) {
        Log::Warning(LogTranslationEditor, "The translation could not be written ({Error}): {Text}",
                     ErrorCodeName(written.Error()), editing_.Workspace().Problem());
    }

    const bool done = written && (written.Value() == TranslationWriteResult::Written ||
                                  written.Value() == TranslationWriteResult::Unchanged);
    // 다시 읽으면 Problem이 바뀌므로 화면을 바꾸기 전에 말을 만든다.
    const Text problem =
        done ? Text() : (written ? TranslationWriteProblemText(written.Value()) : ReadProblem());
    SetStatus(done ? Text(Loc("TranslationEditor.Status.Saved", "Saved.")) : Text());
    UpdateOptions();
    UpdateCounts();
    UpdateNotice();
    list_->Refresh();
    details_->Refresh(problem);
    return done;
}

void TranslationPanel::AskToClear() noexcept {
    if (dialog_ && dialog_->IsOpen()) {
        return;
    }

    const usize row = editing_.SelectedRow();
    const StringView key = editing_.Workspace().Inspection().sources[row].key;
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, platform_);
    Result<void> shown =
        dialog ? dialog.Value()->Initialize(
                     {.category = ui::AppMessageCategory::Warning,
                      .type = ui::AppMessageType::YesNo,
                      .message = Text::Format(
                          Loc("TranslationEditor.Clear.Question",
                              "Remove the saved translation of {Key}? This cannot be undone here."),
                          {{"Key", Text::FromValue(key)}}),
                      .title = Text(Loc("TranslationEditor.Clear.Title", "Clear Translation"))})
               : Result<void>::Failure(dialog.Error());
    if (shown) {
        // 대화상자는 모달이라 답할 때까지 고른 행이 바뀌지 않는다.
        TranslationPanel* self = this;
        shown = dialog.Value()->Show(*this, ui::MessageDialog::ResultCallback::CreateLambda(
                                                [self](ui::AppReturnType result) noexcept {
                                                    if (result == ui::AppReturnType::Yes) {
                                                        self->ApplyClear();
                                                    }
                                                }));
    }

    if (!shown) {
        Log::Warning(LogTranslationEditor, "The question could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        return;
    }

    dialog_ = dialog.Value();
}

void TranslationPanel::ApplyClear() noexcept {
    if (editing_.SelectedRow() == IndexNone) {
        return;
    }

    if (ShowWriteResult(editing_.Clear(editing_.SelectedRow()))) {
        SetStatus(Text(Loc("TranslationEditor.Status.Cleared", "The translation was removed.")));
    }
}

void TranslationPanel::SaveAll() noexcept {
    const auto saved = editing_.SaveDrafts();
    if (!saved) {
        WarnFailure("saved", saved.Error());
        Refresh();
        details_->Refresh(ReadProblem());
        return;
    }

    ShowSaveSummary(saved.Value());
}

void TranslationPanel::ShowSaveSummary(const TranslationSaveSummary& summary) noexcept {
    // 다시 읽으면 Problem이 바뀌므로 화면을 바꾸기 전에 말을 만든다.
    Text problem;
    if (summary.left != 0) {
        problem =
            summary.firstLeft ? TranslationWriteProblemText(*summary.firstLeft) : ReadProblem();
    }

    Refresh();
    if (summary.left == 0) {
        SetStatus(Text::Format(
            Loc("TranslationEditor.Status.SavedAll",
                "{Count, plural, one {# translation was saved.} other {# translations were "
                "saved.}}"),
            {{"Count", static_cast<int64>(summary.saved)}}));
        return;
    }

    SetStatus(Text::Format(
        Loc("TranslationEditor.Status.SavedSome",
            "{Count, plural, one {# translation was saved.} other {# translations were saved.}} "
            "{Left, plural, one {# could not be saved.} other {# could not be saved.}}"),
        {{"Count", static_cast<int64>(summary.saved)},
         {"Left", static_cast<int64>(summary.left)}}));
    details_->Refresh(problem);
    list_->RevealSelected();
}

Text TranslationPanel::ReadProblem() const noexcept {
    const StringView problem = editing_.Workspace().Problem();
    return problem.IsEmpty() ? Text(UnknownProblemText) : Text::FromValue(problem);
}

void TranslationPanel::Refresh() noexcept {
    UpdateOptions();
    UpdateCounts();
    UpdateNotice();
    list_->Refresh();
    details_->Refresh(Text());
}

void TranslationPanel::UpdateOptions() noexcept {
    const TranslationWorkspace& workspace = editing_.Workspace();
    Array<StringView> options(allocator_);
    Result<void> updated = Result<void>::Success();
    int32 selected = -1;
    for (const CultureTag& culture : workspace.Cultures()) {
        if (culture == workspace.Culture()) {
            selected = static_cast<int32>(options.Size());
        }

        if (updated) {
            updated = options.TryPushBack(culture.View());
        }
    }

    if (updated) {
        updated = cultures_->SetOptions(options.View());
    }

    if (updated) {
        updated = cultures_->Select(selected);
    }

    // 첫 항목(빈 이름)은 모든 영역이다.
    options.Clear();
    selected = 0;
    if (updated) {
        updated = options.TryPushBack(StringView());
    }

    for (const String& area : workspace.Areas()) {
        if (area.View() == editing_.Area()) {
            selected = static_cast<int32>(options.Size());
        }

        if (updated) {
            updated = options.TryPushBack(area.View());
        }
    }

    if (updated) {
        updated = areas_->SetOptions(options.View());
    }

    if (updated) {
        updated = areas_->Select(selected);
    }

    if (!updated) {
        Log::Warning(LogTranslationEditor, "The translation filters could not be shown ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

void TranslationPanel::UpdateCounts() noexcept {
    Result<void> updated = Result<void>::Success();
    for (usize index = 0; updated && index < TranslationTabCount; ++index) {
        const auto tab = static_cast<TranslationTab>(index);
        updated = tabs_->SetSegmentText(index, TranslationTabText(tab, editing_.TabCount(tab)));
    }

    constexpr double PercentScale = 100.0;
    if (updated) {
        updated = ui::BindPlainLabel(
            *progress_, shaper_,
            Text::Format(
                Loc("TranslationEditor.Progress", "{Fraction, number, percent} complete"),
                {{"Fraction", static_cast<double>(editing_.CompletedPercent()) / PercentScale}}),
            ui::NormalFontSize);
    }

    saveAll_->SetEnabled(editing_.OpenDraftCount() != 0);
    if (!updated) {
        Log::Warning(LogTranslationEditor, "The translation counts could not be shown ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

void TranslationPanel::UpdateNotice() noexcept {
    const bool noCulture = editing_.Workspace().Cultures().IsEmpty();
    const bool hidden = failed_ || noCulture;
    (void)body_->SetActiveIndex(hidden ? NoticePage : BodyPage);
    for (ui::Element* part :
         {static_cast<ui::Element*>(progress_.Get()), static_cast<ui::Element*>(areas_.Get()),
          static_cast<ui::Element*>(search_.Get()), static_cast<ui::Element*>(tabs_.Get())}) {
        part->SetEnabled(!hidden);
    }

    cultures_->SetEnabled(!noCulture);
    if (!hidden) {
        return;
    }

    const Text text =
        failed_ ? Text::Format(Loc("TranslationEditor.Notice.Failed",
                                   "The text files could not be read.\n\n{Problem}\n\nRun the "
                                   "text-check command to see every problem, fix the files, and "
                                   "reload."),
                               {{"Problem", ReadProblem()}})
                : Text(Loc("TranslationEditor.Notice.NoLanguages",
                           "There is no language to translate into yet.\n\nA language is a folder "
                           "next to the 'en' folder in Content/Localization, for example 'ko' or "
                           "'fr'. Add the folder and reload."));
    if (auto bound = ui::BindPlainLabel(*notice_, shaper_, text, ui::NormalFontSize); !bound) {
        Log::Warning(LogTranslationEditor, "The translation notice could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void TranslationPanel::SetStatus(const Text& text) noexcept {
    if (auto bound =
            ui::BindPlainLabel(*status_, shaper_, ui::BlankIfEmpty(text), ui::NormalFontSize);
        !bound) {
        Log::Warning(LogTranslationEditor, "The translation status could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

StringView TranslationPanel::ProgressText() const noexcept {
    return progress_->GetText();
}

StringView TranslationPanel::StatusText() const noexcept {
    return status_->GetText();
}

StringView TranslationPanel::NoticeText() const noexcept {
    return body_->ActiveChild() == body_->ChildAt(NoticePage) ? notice_->GetText() : StringView();
}

void TranslationPanel::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!stack_) {
        return;
    }

    // 화면 언어가 바뀌면 원문과 번역의 정렬 순서와 언어 이름이 달라진다.
    if (auto ordered = editing_.RefreshOrder(); !ordered) {
        WarnFailure("sorted", ordered.Error());
    }

    UpdateOptions();
    list_->Refresh();
}

Vec2 TranslationPanel::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> TranslationPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
