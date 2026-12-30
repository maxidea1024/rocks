#include "TranslationDetailsView.h"

#include "TranslationEditing.h"
#include "TranslationEditorLog.h"
#include "TranslationPanelText.h"
#include "TranslationScreens.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <RasterCodec/RasterDecode.h>
#include <TextCatalog/TranslatedTextCheck.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/ColorRef.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float DetailsPadding = 8.0f;
constexpr float DetailsGap = 4.0f;
// 버튼 줄이 받은 폭을 알기 전 첫 측정의 줄 폭이다. 작게 두면 첫 프레임에 여러 줄로 재어 아래
// 글상자가 밀렸다 돌아온다(UE PropertyCustomizationHelpers도 같은 까닭으로 2000을 준다).
constexpr float DetailsButtonsFirstMeasureExtent = 2000.0f;
constexpr float MinTextBoxHeight = 40.0f;
constexpr float SourceBoxShare = 1.0f;
constexpr float TranslationBoxShare = 1.4f;
constexpr float EditorsShare = 0.68f;
constexpr float FactsShare = 0.32f;
constexpr float MinEditorsWidth = 220.0f;
constexpr float MinFactsWidth = 140.0f;

// 쓸 수 없는 행에 보일 진단의 최대 수다(모두 보려면 text-check를 돌린다).
constexpr usize MaxBlockReasons = 3;

constexpr usize EmptyPage = 0;
constexpr usize RowPage = 1;

struct CommandLook {
    TextLiteral text;
    TextLiteral toolTip;
    ui::ActionButtonKind kind;
};

// TranslationDetailsCommand의 차례다.
constexpr CommandLook CommandLooks[] = {
    {ui::CommonText::Save,
     Loc("TranslationEditor.Command.SaveToolTip", "Writes this translation to its file."),
     ui::ActionButtonKind::Primary},
    {Loc("TranslationEditor.Command.SaveAndNext", "Save & Next"),
     Loc("TranslationEditor.Command.SaveAndNextToolTip",
         "Writes this translation and goes to the next text in the list. Press Ctrl+Enter (Cmd+"
         "Enter on a Mac) in the text box to do the same."),
     ui::ActionButtonKind::Default},
    {Loc("TranslationEditor.Command.SaveAsReviewed", "Save as Reviewed"),
     Loc("TranslationEditor.Command.SaveAsReviewedToolTip",
         "Writes this translation and marks it as reviewed."),
     ui::ActionButtonKind::Default},
    {Loc("TranslationEditor.Command.Revert", "Revert"),
     Loc("TranslationEditor.Command.RevertToolTip",
         "Discards the changes that are not saved and shows the saved translation."),
     ui::ActionButtonKind::Default},
    {Loc("TranslationEditor.Command.Clear", "Clear Translation"),
     Loc("TranslationEditor.Command.ClearToolTip",
         "Removes the saved translation. The source text is shown instead."),
     ui::ActionButtonKind::Default},
};
static_assert(sizeof(CommandLooks) / sizeof(CommandLooks[0]) == TranslationDetailsCommandCount);

void RemoveAllChildren(ui::VerticalStack& stack) noexcept {
    while (stack.ChildCount() != 0) {
        (void)stack.RemoveChild(*stack.ChildAt(stack.ChildCount() - 1));
    }
}

StringView LabelTextAt(const ui::VerticalStack& stack, usize index) noexcept {
    const auto* label = ui::ElementCast<ui::TextLabel>(stack.ChildAt(index));
    return label != nullptr ? label->GetText() : StringView();
}

// 원문의 인자를 "Name (text), Count (number)"로 적는다. 코드에 적는 이름이라 번역하지 않는다.
Result<void> AppendArguments(StringBuilderBase& out,
                             Span<const TextArgumentInspection> arguments) noexcept {
    for (usize at = 0; at < arguments.Size(); ++at) {
        out.Append(at == 0 ? "" : ", ")
            .Append(arguments[at].name)
            .Append(" (")
            .Append(TextArgumentKindName(arguments[at].kind))
            .Append(")");
    }

    return out.Status();
}

} // namespace

TranslationDetailsView::TranslationDetailsView(Allocator& allocator,
                                               SharedPtr<ui::TextShaper> shaper,
                                               ui::Platform platform,
                                               TranslationEditing& editing) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      editing_(editing), screenKey_(allocator), boxKey_(allocator) {
}

TranslationDetailsView::~TranslationDetailsView() noexcept {
    ReleaseScreen();
}

Result<void> TranslationDetailsView::Initialize(Args&& args) noexcept {
    if (pages_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    auto pages = SharedPtr<ui::Switcher>::TryMake(allocator_, allocator_);
    auto empty = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto hint = ui::MakePlainLabel(
        allocator_, shaper_,
        Text(Loc("TranslationEditor.Details.Empty", "Select a text in the list to translate it.")),
        ui::NormalFontSize);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto facts = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto factsFrame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!pages || !empty || !hint || !splitter || !facts || !scroll || !factsFrame) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto editors = MakeEditors();
    if (!editors) {
        return Result<void>::Failure(editors.Error());
    }

    hint.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    empty.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    facts_ = facts.Value();
    factsScroll_ = scroll.Value();
    const Vec4 padding{DetailsPadding, DetailsPadding, DetailsPadding, DetailsPadding};
    Result<void> built = empty.Value()->SetStyleBrush(ui::StyleBrush::None());
    if (built) {
        built = empty.Value()->TryAddChild(hint.Value());
    }

    if (built) {
        built = factsFrame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = factsFrame.Value()->SetPadding(padding);
    }

    if (built) {
        built = factsFrame.Value()->TryAddChild(facts_);
    }

    if (built) {
        built = factsScroll_->TryAddChild(factsFrame.Value());
    }

    if (built) {
        built = splitter.Value()->AddSlot(editors.Value(),
                                          {.value = EditorsShare, .minSize = MinEditorsWidth});
    }

    if (built) {
        built = splitter.Value()->AddSlot(factsScroll_,
                                          {.value = FactsShare, .minSize = MinFactsWidth});
    }

    if (built) {
        built = pages.Value()->TryAddChild(empty.Value());
    }

    if (built) {
        built = pages.Value()->TryAddChild(splitter.Value());
    }

    if (built) {
        built = TryAddChild(pages.Value());
    }

    if (built) {
        pages_ = pages.Value();
        Refresh(Text());
    }

    return built;
}

Result<void> TranslationDetailsView::AddCaption(ui::VerticalStack& stack,
                                                TextLiteral text) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(text), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    return stack.TryAddSlot(label.Value(), {.after = DetailsGap});
}

Result<SharedPtr<ui::Element>> TranslationDetailsView::MakeEditors() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    constexpr bool Multiline = true;
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto source = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                          platform_, Multiline);
    auto translation = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                               platform_, Multiline);
    auto messages = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!frame || !stack || !source || !translation || !messages) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto buttons = MakeButtons();
    if (!buttons) {
        return buttons;
    }

    source_ = source.Value();
    translation_ = translation.Value();
    messages_ = messages.Value();
    Result<void> built = messages_->SetSpacing(DetailsGap);
    if (built) {
        built = source_->Initialize({}, ui::NormalFontSize);
    }

    if (built) {
        built = translation_->Initialize({}, ui::NormalFontSize);
    }

    // 상자의 폭에서 줄을 바꾼다.
    if (built) {
        built = source_->Editor().Label().SetLayoutOptions(0, text::TextAlignment::Left, AutoWrap);
    }

    if (built) {
        built =
            translation_->Editor().Label().SetLayoutOptions(0, text::TextAlignment::Left, AutoWrap);
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    source_->Editor().SetReadOnly(true);
    TranslationDetailsView* self = this;
    translation_->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [self](StringView text) noexcept { self->EditText(text); }));
    translation_->Editor().SetOnKeyPreview(
        Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
            [self](const ui::KeyEvent& key) noexcept { return self->PreviewKey(key); }));

    built = AddCaption(*stack.Value(), Loc("TranslationEditor.Details.Source", "Source"));
    if (built) {
        ui::StackSlot slot = ui::Fill(SourceBoxShare);
        slot.minSize = MinTextBoxHeight;
        slot.after = DetailsPadding;
        built = stack.Value()->TryAddSlot(source_, slot);
    }

    if (built) {
        built =
            AddCaption(*stack.Value(), Loc("TranslationEditor.Details.Translation", "Translation"));
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(TranslationBoxShare);
        slot.minSize = MinTextBoxHeight;
        built = stack.Value()->TryAddSlot(translation_, slot);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(messages_, {.before = DetailsGap});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(buttons.Value(), {.before = DetailsPadding});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = frame.Value()->SetPadding(
            {DetailsPadding, DetailsPadding, DetailsPadding, DetailsPadding});
    }

    if (built) {
        built = frame.Value()->TryAddChild(stack.Value());
    }

    return built ? Made::Success(frame.Value()) : Made::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> TranslationDetailsView::MakeButtons() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::WrapStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Made::Failure(row.Error());
    }

    row.Value()->SetUseAllottedSize(true);
    Result<void> built = row.Value()->SetSpacing({DetailsGap, DetailsGap});
    if (built) {
        built = row.Value()->SetPreferredExtent(DetailsButtonsFirstMeasureExtent);
    }

    for (usize index = 0; built && index < TranslationDetailsCommandCount; ++index) {
        auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
        if (!button) {
            return Made::Failure(button.Error());
        }

        TranslationDetailsView* self = this;
        const auto command = static_cast<TranslationDetailsCommand>(index);
        built = button.Value()->Initialize(
            {.kind = CommandLooks[index].kind,
             .text = Text(CommandLooks[index].text),
             .onClicked = Delegate<void()>::CreateLambda(
                 [self, command]() noexcept { self->args_.onCommand.ExecuteIfBound(command); })});
        if (built) {
            built = ui::SetTextToolTip(*button.Value(), allocator_, shaper_,
                                       Text(CommandLooks[index].toolTip));
        }

        if (built) {
            built = row.Value()->TryAddChild(button.Value());
        }

        buttons_[index] = button.Value();
    }

    return built ? Made::Success(row.Value()) : Made::Failure(built.Error());
}

void TranslationDetailsView::Refresh(const Text& problem) noexcept {
    const usize row = editing_.SelectedRow();
    (void)pages_->SetActiveIndex(row == IndexNone ? EmptyPage : RowPage);
    if (row == IndexNone) {
        return;
    }

    if (auto shown = ShowRow(row, problem); !shown) {
        Log::Warning(LogTranslationEditor, "The selected text could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> TranslationDetailsView::ShowRow(usize row, const Text& problem) noexcept {
    loading_ = true;
    Result<void> shown =
        source_->Editor().SetText(editing_.Workspace().Inspection().sources[row].source);
    if (shown) {
        shown = translation_->Editor().SetText(editing_.EditedText(row));
    }

    loading_ = false;
    // 글이 같은 다른 항목으로 옮기면 SetText가 되돌리기를 비우지 않는다. 앞 항목의 고침이 이
    // 항목으로 오지 않게 한다.
    const StringView key = editing_.Workspace().Inspection().sources[row].key;
    if (!(boxCulture_ == editing_.Workspace().Culture()) || boxKey_.View() != key) {
        translation_->Editor().ClearHistory();
        boxCulture_ = editing_.Workspace().Culture();
        if (auto kept = boxKey_.TryAssign(key); shown && !kept) {
            shown = Move(kept);
        }
    }

    translation_->Editor().SetReadOnly(!editing_.IsWritable(row));
    if (shown) {
        shown = ShowMessages(row, problem);
    }

    if (shown) {
        shown = ShowFacts(row);
    }

    UpdateButtons(row);
    return shown;
}

Result<void> TranslationDetailsView::ShowMessages(usize row, const Text& problem) noexcept {
    RemoveAllChildren(*messages_);
    const TranslationRow& shown = editing_.Workspace().Rows()[row];
    Result<void> added = Result<void>::Success();
    if (!editing_.IsWritable(row)) {
        added = AddMessage(
            TranslationWriteProblemText(shown.blocked ? TranslationWriteResult::Blocked
                                                      : TranslationWriteResult::NoCultureFolder),
            ui::ThemeSlot::Warning);
        if (added && shown.blocked) {
            added = AddBlockReasons(shown);
        }
    } else if (!problem.IsEmpty()) {
        added = AddMessage(problem, ui::ThemeSlot::Error);
    }

    if (added) {
        added = AddChangeNotices(row);
    }

    // 아직 쓰지 않은 번역은 틀린 것이 아니다.
    if (!added || editing_.EditedText(row).IsEmpty()) {
        return added;
    }

    if (auto checked = editing_.Check(row); !checked) {
        return checked;
    }

    for (const TranslatedTextFinding& finding : editing_.Workspace().Findings()) {
        if (added) {
            added = AddMessage(
                Text::Format(Loc("TranslationEditor.Finding", "The translation {Message}."),
                             {{"Message", Text::FromValue(finding.message.View())}}),
                finding.severity == TextCatalogSeverity::Error ? ui::ThemeSlot::Error
                                                               : ui::ThemeSlot::Warning);
        }
    }

    return added;
}

Result<void> TranslationDetailsView::AddChangeNotices(usize row) noexcept {
    Result<void> added = Result<void>::Success();
    if (editing_.SavedTextChanged(row)) {
        const StringView saved = editing_.SavedText(row);
        added = AddMessage(
            saved.IsEmpty()
                ? Text(Loc("TranslationEditor.Changed.Removed",
                           "The saved translation was removed after you started editing."))
                : Text::Format(Loc("TranslationEditor.Changed.Saved",
                                   "The saved translation changed after you started editing. It is "
                                   "now: {Translation}"),
                               {{"Translation", Text::FromValue(saved)}}),
            ui::ThemeSlot::Warning);
    }

    if (added && editing_.SourceChanged(row)) {
        added = AddMessage(
            Text::Format(Loc("TranslationEditor.Changed.Source",
                             "The source text changed after you started editing. It was: {Source}"),
                         {{"Source", Text::FromValue(editing_.DraftSource(row))}}),
            ui::ThemeSlot::Warning);
    }

    return added ? editing_.MarkDraftSeen(row) : Move(added);
}

Result<void> TranslationDetailsView::AddBlockReasons(const TranslationRow& row) noexcept {
    const TextCatalogInspection& inspection = editing_.Workspace().Inspection();
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : inspection.diagnostics) {
        // 항목이 있으면 그 자리의 진단, 없으면 통째로 거부한 파일의 진단이다.
        const bool matches =
            row.entry == IndexNone
                ? diagnostic.fileRejected
                : diagnostic.line == inspection.entries[row.entry].line &&
                      diagnostic.file.View() ==
                          inspection.files[inspection.entries[row.entry].file].View();
        if (!matches || diagnostic.severity != TextCatalogSeverity::Error) {
            continue;
        }

        if (count == MaxBlockReasons) {
            break;
        }

        ++count;
        StringBuilder<256> line(allocator_);
        auto written = line.TryAppendFormat("{}:{}: {}", diagnostic.file.View(), diagnostic.line,
                                            diagnostic.message.View());
        if (written) {
            written = AddMessage(Text::FromValue(line.View()), ui::ThemeSlot::Error);
        }

        if (!written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> TranslationDetailsView::AddMessage(const Text& text, ui::ThemeSlot color) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(color));
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, AutoWrap);
    return wrapped ? messages_->TryAddSlot(label.Value(), {}) : Move(wrapped);
}

Result<void> TranslationDetailsView::ShowFacts(usize row) noexcept {
    RemoveAllChildren(*facts_);
    const TextCatalogInspection& inspection = editing_.Workspace().Inspection();
    const TextSourceInspection& source = inspection.sources[row];
    const TranslationRow& shown = editing_.Workspace().Rows()[row];
    Result<void> added =
        AddFact(Loc("TranslationEditor.Fact.Key", "Key"), Text::FromValue(source.key));
    if (added) {
        added = AddFact(Loc("TranslationEditor.Fact.State", "State"),
                        TranslationStateText(shown.state));
    }

    // 낡은 번역은 무엇이 바뀌었는지 견줄 수 있어야 한다.
    if (added && shown.entry != IndexNone && inspection.entries[shown.entry].stale) {
        added = AddFact(Loc("TranslationEditor.Fact.OldSource", "Source when translated"),
                        Text::FromValue(inspection.entries[shown.entry].translatedFrom));
    }

    if (added) {
        added = AddFact(Loc("TranslationEditor.Fact.Note", "Note"), Text::FromValue(source.note));
    }

    if (added) {
        added = AddFact(Loc("TranslationEditor.Fact.Context", "Context"),
                        Text::FromValue(source.context));
    }

    if (added) {
        added =
            AddFact(Loc("TranslationEditor.Fact.Asset", "Asset"), Text::FromValue(source.asset));
    }

    if (added) {
        added = AddFact(Loc("TranslationEditor.Fact.Field", "Place in the asset"),
                        Text::FromValue(source.field));
    }

    if (added && source.argumentCount != 0) {
        StringBuilder<256> arguments(allocator_);
        added = AppendArguments(arguments, inspection.arguments.View().Slice(source.firstArgument,
                                                                             source.argumentCount));
        if (added) {
            added = AddFact(Loc("TranslationEditor.Fact.Arguments", "Arguments"),
                            Text::FromValue(arguments.View()));
        }
    }

    if (added && source.maxChars != 0) {
        added = AddFact(Loc("TranslationEditor.Fact.MaxCharacters", "Character limit"),
                        Text::Format(Loc("TranslationEditor.Fact.Number", "{Count, number}"),
                                     {{"Count", static_cast<int64>(source.maxChars)}}));
    }

    if (added) {
        StringBuilder<256> place(allocator_);
        place.Append(editing_.Workspace().ShortPath(inspection.files[source.file].View()))
            .Append(":");
        added = place.TryAppendFormat("{}", source.line);
        if (added) {
            added = AddFact(Loc("TranslationEditor.Fact.File", "Source file"),
                            Text::FromValue(place.View()));
        }
    }

    return added ? ShowScreen(source.key) : Move(added);
}

Result<void> TranslationDetailsView::ShowScreen(StringView key) noexcept {
    if (args_.screens == nullptr || args_.renderer == nullptr) {
        return Result<void>::Success();
    }

    if (!screenRead_ || screenKey_.View() != key) {
        ReleaseScreen();
        Result<void> read = screenKey_.TryAssign(key);
        if (read) {
            read = ReadScreen(key);
        }

        if (!read) {
            // 그림이 없어도 번역할 수 있다.
            ReleaseScreen();
            Log::Warning(LogTranslationEditor, "The screen of {Key} could not be shown ({Error})",
                         key, ErrorCodeName(read.Error()));
        }

        screenRead_ = true;
    }

    if (!screen_) {
        return Result<void>::Success();
    }

    auto added = AddCaption(*facts_, Loc("TranslationEditor.Fact.Screen", "Screen"));
    return added ? facts_->TryAddSlot(screen_, {}) : Move(added);
}

Result<void> TranslationDetailsView::ReadScreen(StringView key) noexcept {
    raster::RasterImage pixels(allocator_);
    const auto found = args_.screens->Load(key, pixels);
    if (!found || !found.Value()) {
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    }

    auto fit = SharedPtr<ui::FitBox>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<ui::Image>::TryMake(allocator_, allocator_);
    if (!fit || !image) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto texture = args_.renderer->CreateTexture(
        {.width = pixels.width, .height = pixels.height, .format = ui::UiTextureFormat::Rgba8Srgb},
        pixels.pixels.View());
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    screenTexture_ = texture.Value();
    Result<void> built = image.Value()->SetBrush(
        {.mode = ui::BrushMode::Image,
         .resource = screenTexture_,
         .imageSize = {static_cast<float>(pixels.width), static_cast<float>(pixels.height)}});
    if (built) {
        fit.Value()->SetFit(ui::FitMode::FitWidth, ui::FitDirection::ShrinkOnly);
        fit.Value()->SetAlignment(ui::StackAlignment::Start, ui::StackAlignment::Start);
        built = fit.Value()->TryAddChild(image.Value());
    }

    if (built) {
        screen_ = fit.Value();
    }

    return built;
}

void TranslationDetailsView::ReleaseScreen() noexcept {
    screen_.Reset();
    if (screenTexture_ != ui::NoUiTexture) {
        args_.renderer->ReleaseTexture(screenTexture_);
        screenTexture_ = ui::NoUiTexture;
    }
}

Result<void> TranslationDetailsView::AddFact(TextLiteral name, const Text& value) noexcept {
    if (value.IsEmpty()) {
        return Result<void>::Success();
    }

    auto caption = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::NormalFontSize);
    auto label = ui::MakePlainLabel(allocator_, shaper_, value, ui::NormalFontSize);
    if (!caption || !label) {
        return Result<void>::Failure(!caption ? caption.Error() : label.Error());
    }

    caption.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto added = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, AutoWrap);
    if (added) {
        added = facts_->TryAddSlot(caption.Value(), {});
    }

    return added ? facts_->TryAddSlot(label.Value(), {.after = DetailsPadding}) : Move(added);
}

void TranslationDetailsView::UpdateButtons(usize row) noexcept {
    const bool writable = editing_.IsWritable(row);
    const bool hasText = !editing_.EditedText(row).IsEmpty();
    for (const auto command :
         {TranslationDetailsCommand::Save, TranslationDetailsCommand::SaveAndNext,
          TranslationDetailsCommand::SaveAsReviewed}) {
        Button(command)->SetEnabled(writable && hasText);
    }

    Button(TranslationDetailsCommand::Revert)->SetEnabled(editing_.HasDraft(row));
    Button(TranslationDetailsCommand::Clear)
        ->SetEnabled(writable && !editing_.SavedText(row).IsEmpty());
}

void TranslationDetailsView::EditText(StringView text) noexcept {
    const usize row = editing_.SelectedRow();
    if (loading_ || row == IndexNone) {
        return;
    }

    if (auto set = editing_.SetDraft(row, text); !set) {
        Log::Warning(LogTranslationEditor, "The edited text could not be kept ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    if (auto shown = ShowMessages(row, Text()); !shown) {
        Log::Warning(LogTranslationEditor, "The edited text could not be checked ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    UpdateButtons(row);
    args_.onDraftChanged.ExecuteIfBound();
}

ui::KeyReply TranslationDetailsView::PreviewKey(const ui::KeyEvent& key) noexcept {
    const bool command = key.chord.control || key.chord.super;
    if (key.input.type != input::InputEventType::KeyDown || key.input.key != input::Key::Enter ||
        !command || key.chord.shift || key.chord.alt) {
        return ui::KeyReply::Unhandled();
    }

    // 글자를 조합하는 중이거나 누르고 있는 키는 저장하지 않는다(줄바꿈도 넣지 않는다).
    if (!key.input.repeat && !translation_->Editor().IsComposing() &&
        Button(TranslationDetailsCommand::SaveAndNext)->IsEnabled()) {
        args_.onCommand.ExecuteIfBound(TranslationDetailsCommand::SaveAndNext);
    }

    return ui::KeyReply::Handled();
}

usize TranslationDetailsView::MessageCount() const noexcept {
    return messages_->ChildCount();
}

StringView TranslationDetailsView::MessageText(usize index) const noexcept {
    return LabelTextAt(*messages_, index);
}

usize TranslationDetailsView::FactCount() const noexcept {
    return facts_->ChildCount();
}

StringView TranslationDetailsView::FactText(usize index) const noexcept {
    return LabelTextAt(*facts_, index);
}

float TranslationDetailsView::FactHeight(usize index) const noexcept {
    return facts_->ChildAt(index)->GetDesiredSize().y;
}

Vec2 TranslationDetailsView::ComputeDesiredSize(float) const noexcept {
    return pages_ ? pages_->GetDesiredSize() : Vec2{};
}

Result<void> TranslationDetailsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return pages_ ? pages_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
