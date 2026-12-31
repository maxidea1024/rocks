#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFacePreviewPanel.h"

#include "EditedFontFiles.h"
#include "EditedFontSource.h"
#include "EditorFontLog.h"
#include "FontFaceIssueText.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Font/FontValidation.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// Docs/Design/Font 17.8·17.9절.
namespace rocks::editor {

namespace {

namespace font_face_preview_panel_file {

constexpr TextLiteral InitialSampleText =
    Loc("FontFaceEditor.Preview.SampleText", "The quick brown fox jumps over the lazy dog");
constexpr TextLiteral RowsToolTipText =
    Loc("FontFaceEditor.Preview.RowsToolTip",
        "Selects which render modes to preview (requires Distance Field Rendering enabled)");
constexpr TextLiteral SizeToolTipText =
    Loc("FontFaceEditor.Preview.SizeToolTip", "The size of the preview text in points");
constexpr TextLiteral FaceToolTipText =
    Loc("FontFaceEditor.Preview.FaceToolTip", "The face of the font file to preview");
constexpr TextLiteral ProjectNoteText =
    Loc("FontFaceEditor.Preview.ProjectNote",
        "Distance field fonts are turned off in this project. Turn on Distance Field Font "
        "Rasterization in the project settings to preview them.");
constexpr TextLiteral NoRendererText =
    Loc("FontFaceEditor.Preview.NoRenderer", "The preview is not available here.");
constexpr TextLiteral NoFileText = Loc(
    "FontFaceEditor.Preview.NoFile", "This font face has no font file. Choose one with Reimport.");
constexpr TextLiteral UnreadableFileText =
    Loc("FontFaceEditor.Preview.UnreadableFile", "The font file could not be read ({Error}).");
constexpr TextLiteral UnreadableFaceText =
    Loc("FontFaceEditor.Preview.UnreadableFace", "The font face could not be read ({Error}).");

constexpr ui::VectorImageKey RowsIcon = ui::VectorImageKey::FromPath("Common/Visible");
// 크기 칸이 세 자리 수를 보일 폭이다.
constexpr float SizeBoxMinWidth = 56.0f;
constexpr float FaceBoxMinWidth = 140.0f;

FontFacePreviewRow RowAt(usize index) noexcept {
    return static_cast<FontFacePreviewRow>(index);
}

} // namespace font_face_preview_panel_file

} // namespace

using namespace font_face_preview_panel_file;

FontFacePreviewPanel::FontFacePreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                           const FontFacePreviewPanelArgs& args) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      shaper_(Move(shaper)), args_(args), sampleText_(allocator) {
}

FontFacePreviewPanel::~FontFacePreviewPanel() noexcept {
    Release();
}

Result<void> FontFacePreviewPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    initialized_ = true;
    if (!shaper_ || args_.document == nullptr || args_.face.IsNull() || args_.packages == nullptr ||
        args_.source == nullptr || args_.files == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.text != nullptr) {
        auto id = args_.source->Attach(*args_.text);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        attached_ = true;
        auto shaper =
            SharedPtr<ui::FontTextShaper>::TryMake(allocator_, allocator_, *args_.text, id.Value());
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        sampleShaper_ = SharedPtr<ui::TextShaper>(shaper.Value());
    }

    for (Row& row : rows_) {
        auto key = TryNewGuid();
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        row.font = {key.Value()};
    }

    if (auto spaced = SetSpacing(ui::DefaultStyleMetrics().spacing.xSmall); !spaced) {
        return spaced;
    }

    if (auto built = BuildSamples(); !built) {
        return built;
    }

    if (auto built = BuildControls(); !built) {
        return built;
    }

    if (auto listening = args_.document->AddListener(*this); !listening) {
        return listening;
    }

    listening_ = true;
    return Result<void>::Success();
}

void FontFacePreviewPanel::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    timer_.Reset();
    if (listening_) {
        args_.document->RemoveListener(*this);
        listening_ = false;
    }

    if (rowsButton_) {
        rowsButton_->DisconnectMenu();
    }

    // 레이블이 글꼴을 놓은 뒤에 소스에서 줄을 뺀다.
    for (Row& row : rows_) {
        if (row.sample) {
            (void)grid_->RemoveChild(*row.sample);
            (void)grid_->RemoveChild(*row.name);
        }

        row.sample = {};
        row.name = {};
        if (attached_) {
            args_.source->RemoveRow(row.font);
        }
    }

    sampleShaper_ = {};
    file_ = {};
    if (attached_) {
        // 다른 창이 소스를 계속 쓰면 이 창의 글꼴이 다음 글리프 비움까지 남으므로 지금 놓는다.
        args_.text->ReleaseUnusedFonts();
        args_.source->Detach();
        attached_ = false;
    }

    shown_ = 0;
    args_ = {};
}

Result<void> FontFacePreviewPanel::BuildSamples() noexcept {
    auto rows =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto columns =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto message = ui::MakePlainLabel(allocator_, shaper_, Text(NoFileText), ui::NormalFontSize);
    if (!rows || !columns || !stack || !grid || !message) {
        return Result<void>::Failure(!message ? message.Error() : ErrorCode::OutOfMemory);
    }

    grid_ = Move(grid.Value());
    message_ = Move(message.Value());
    // 세로 휠은 바깥 스크롤이 받는다.
    columns.Value()->SetWheelPolicy(ui::ConsumeMouseWheel::Never);
    message_->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = message_->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    if (built) {
        built = columns.Value()->TryAddChild(SharedPtr<ui::Element>(grid_));
    }

    if (built) {
        built = stack.Value()->TryAddChild(SharedPtr<ui::Element>(columns.Value()));
    }

    if (built) {
        built = stack.Value()->TryAddChild(SharedPtr<ui::Element>(message_));
    }

    if (built) {
        built = rows.Value()->TryAddChild(SharedPtr<ui::Element>(stack.Value()));
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(rows.Value()), ui::Fill(1.0f)) : Move(built);
}

Result<void> FontFacePreviewPanel::BuildControls() noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto textBox =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform, false);
    auto sizeBox =
        SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform);
    auto faceBox = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!row || !textBox || !sizeBox || !faceBox) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    textBox_ = Move(textBox.Value());
    sizeBox_ = Move(sizeBox.Value());
    faceBox_ = Move(faceBox.Value());

    // 처음 글은 창의 언어로 푼다. 풀지 못하면 원문이다.
    const Text initial(InitialSampleText);
    if (auto resolved = ResolveDisplayText(initial, sampleText_);
        !resolved && sampleText_.IsEmpty()) {
        if (auto assigned = sampleText_.TryAssign(initial.SourcePattern()); !assigned) {
            return assigned;
        }
    }

    FontFacePreviewPanel* self = this;
    Result<void> built = textBox_->Initialize(sampleText_.View(), ui::NormalFontSize);
    if (built) {
        textBox_->SetSelectAllTextWhenFocused(true);
        textBox_->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
            [self](StringView value) noexcept { self->SetPreviewText(value); }));
        built = sizeBox_->Initialize(ui::NormalFontSize, false);
    }

    if (built) {
        built = sizeBox_->SetNumericKind(ui::NumericKind::Int32);
    }

    if (built) {
        built = sizeBox_->SetValueRange(static_cast<double>(MinFontFacePreviewSize),
                                        static_cast<double>(MaxFontFacePreviewSize));
    }

    if (built) {
        built = sizeBox_->SetValue(static_cast<double>(size_));
    }

    if (built) {
        sizeBox_->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
            [self](double value, ui::SpinCommitReason) noexcept {
                self->SetPreviewSize(static_cast<int32>(value));
            }));
        built = ui::SetTextToolTip(*sizeBox_, allocator_, shaper_, Text(SizeToolTipText));
    }

    if (built) {
        built = faceBox_->Initialize(
            {.fontSize = ui::NormalFontSize,
             .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [self](int32 index, StringView, ui::SelectionCause cause) noexcept {
                     if (cause != ui::SelectionCause::Direct) {
                         self->SelectSubFace(index);
                     }
                 })});
    }

    if (built) {
        faceBox_->SetVisibility(ui::Visibility::Collapsed);
        built = ui::SetTextToolTip(*faceBox_, allocator_, shaper_, Text(FaceToolTipText));
    }

    if (built) {
        built = BuildRowsButton();
    }

    if (built) {
        built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.xSmall);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(textBox_), ui::Fill(1.0f));
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(sizeBox_),
            {.minSize = SizeBoxMinWidth, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(faceBox_),
            {.minSize = FaceBoxMinWidth, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(rowsButton_),
                                        {.alignment = ui::StackAlignment::Center});
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto) : Move(built);
}

Result<void> FontFacePreviewPanel::BuildRowsButton() noexcept {
    auto button = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    if (auto drawn =
            icon.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(RowsIcon, ui::icons::Icon16));
        !drawn) {
        return drawn;
    }

    rowsButton_ = Move(button.Value());
    if (auto built = rowsButton_->Construct({.content = icon.Value(),
                                             .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                 this, &FontFacePreviewPanel::MakeRowsMenu)});
        !built) {
        return built;
    }

    if (auto styled = rowsButton_->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
        !styled) {
        return styled;
    }

    rowsButton_->SetEnabled(false);
    return ui::SetTextToolTip(*rowsButton_, allocator_, shaper_, Text(RowsToolTipText));
}

Result<SharedPtr<ui::Element>> FontFacePreviewPanel::MakeRowsMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *rowsButton_, shaper_, *rowsButton_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), rowsButton_.Get());
    FontFacePreviewPanel* self = this;
    for (usize index = 0; index < FontFacePreviewRowCount; ++index) {
        const FontFacePreviewRow row = RowAt(index);
        // 여러 줄을 이어 고르게 메뉴가 열린 채로 있다.
        menu.AddEntry(Text(FontFacePreviewRowMenuText(row)),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, row]() noexcept { self->ToggleRow(row); }),
                       .isChecked = Delegate<bool()>::CreateLambda([self, row]() noexcept {
                           return (self->chosen_ & FontFacePreviewRowBit(row)) != 0;
                       }),
                       .check = ui::MenuCheckKind::Check,
                       .toolTip = Text(FontFacePreviewRowToolTip(row)),
                       .keepsMenuOpen = true});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

Result<void> FontFacePreviewPanel::Arrange(const ui::Geometry& geometry) noexcept {
    // 프로젝트 설정(ui.font.distance_field_enable)은 문서 밖에서 바뀐다. 바뀌면 글자를 다시
    // 만드느라 배치도 다시 한다.
    if (!released_ && args_.text != nullptr) {
        const bool isProjectEnabled = args_.text->RasterPolicy().enabled;
        dirty_ =
            dirty_ || (comparesModes_ && !isProjectEnabled) || (showsNote_ && isProjectEnabled);
    }

    if (dirty_) {
        StartRefresh();
    }

    return StackPanel::Arrange(geometry);
}

void FontFacePreviewPanel::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    RequestRefresh();
}

void FontFacePreviewPanel::RequestRefresh() noexcept {
    dirty_ = true;
    StartRefresh();
}

void FontFacePreviewPanel::StartRefresh() noexcept {
    if (timer_ || released_ || !initialized_) {
        return;
    }

    ui::Application* const app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (app == nullptr || !self) {
        return;
    }

    FontFacePreviewPanel* panel = this;
    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([panel](double) noexcept {
                                 if (panel->dirty_) {
                                     // 한 프레임을 더 돈다. 바뀐 글꼴은 다음 프레임에 글자에
                                     // 나타난다.
                                     panel->Refresh();
                                     return;
                                 }

                                 panel->timer_.Reset();
                             }));
    if (!timer) {
        Report(timer.Error());
        return;
    }

    timer_ = Move(timer.Value());
}

void FontFacePreviewPanel::Refresh() noexcept {
    dirty_ = false;
    if (released_ || !grid_) {
        return;
    }

    Subject subject;
    Text problem;
    if (ReadSubject(subject, problem)) {
        ShowSubject(subject);
    } else {
        ShowProblem(Move(problem));
    }
}

bool FontFacePreviewPanel::ReadSubject(Subject& out, Text& problem) noexcept {
    if (!sampleShaper_) {
        problem = Text(NoRendererText);
        return false;
    }

    const auto fail = [&problem](const TextLiteral& pattern, ErrorCode error) noexcept {
        problem = Text::Format(pattern, {{"Error", Text::FromValue(ErrorCodeName(error))}});
        return false;
    };
    const TransactionHistory& history = args_.document->History();
    ObjectRegistry& registry = history.Registry();
    Array<FontFaceIssue> issues(allocator_);
    if (auto checked = ValidateFontFace(registry, history.Access(), args_.face, issues); !checked) {
        return fail(UnreadableFaceText, checked.Error());
    }

    if (!issues.IsEmpty()) {
        problem = Text(FontFaceIssueText(issues[0]));
        return false;
    }

    BulkDataRef source;
    {
        auto borrowed = registry.Resolve<FontFace>(history.Access(), args_.face);
        auto face =
            borrowed ? borrowed.Value().Get() : Result<FontFace*>::Failure(borrowed.Error());
        if (!face) {
            return fail(UnreadableFaceText, face.Error());
        }

        source = face.Value()->sourceData;
        out.desc = MakeFontFaceDesc(*face.Value(), {}, 0, true);
    }

    if (source.IsEmpty()) {
        problem = Text(NoFileText);
        return false;
    }

    auto file = args_.files->Open(*args_.packages, args_.asset, source);
    if (!file) {
        return fail(UnreadableFileText, file.Error());
    }

    out.file = Move(file.Value());
    subFace_ = math::Clamp(subFace_, 0, static_cast<int32>(out.file->faces.Size()) - 1);
    out.desc.data = out.file->data;
    out.desc.subFaceIndex = subFace_;
    out.conditions = {.isFaceEnabled = out.desc.distanceField.enabled,
                      .isProjectEnabled = args_.text->RasterPolicy().enabled,
                      .isScalable = out.file->faces[static_cast<usize>(subFace_)].scalable};
    return true;
}

void FontFacePreviewPanel::ShowSubject(const Subject& subject) noexcept {
    file_ = subject.file;
    problem_ = Text();
    comparesModes_ = subject.conditions.ComparesModes();
    showsNote_ = subject.conditions.isFaceEnabled && subject.conditions.isScalable &&
                 !subject.conditions.isProjectEnabled;
    shown_ = ShownFontFacePreviewRows(subject.conditions, chosen_);
    rowsButton_->SetEnabled(comparesModes_);

    Result<void> updated = UpdateFaces(*subject.file);
    for (usize index = 0; index < FontFacePreviewRowCount; ++index) {
        const FontFacePreviewRow row = RowAt(index);
        const bool isShown = (shown_ & FontFacePreviewRowBit(row)) != 0;
        if (isShown && updated) {
            updated = UpdateRow(row, subject.desc, comparesModes_);
        }

        if (rows_[index].sample) {
            rows_[index].sample->SetVisibility(isShown ? ui::Visibility::Visible
                                                       : ui::Visibility::Collapsed);
            rows_[index].name->SetVisibility(isShown && comparesModes_ ? ui::Visibility::Visible
                                                                       : ui::Visibility::Collapsed);
        }
    }

    if (updated && showsNote_) {
        updated = ui::BindPlainLabel(*message_, shaper_, Text(ProjectNoteText), ui::NormalFontSize);
    }

    message_->SetVisibility(showsNote_ ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    Report(updated ? ErrorCode::None : updated.Error());
}

void FontFacePreviewPanel::ShowProblem(Text&& problem) noexcept {
    problem_ = Move(problem);
    file_ = {};
    shown_ = 0;
    comparesModes_ = false;
    showsNote_ = false;
    rowsButton_->SetEnabled(false);
    faceBox_->SetVisibility(ui::Visibility::Collapsed);
    for (const Row& row : rows_) {
        if (row.sample) {
            row.sample->SetVisibility(ui::Visibility::Collapsed);
            row.name->SetVisibility(ui::Visibility::Collapsed);
        }
    }

    auto bound = ui::BindPlainLabel(*message_, shaper_, problem_, ui::NormalFontSize);
    message_->SetVisibility(ui::Visibility::Visible);
    Report(bound ? ErrorCode::None : bound.Error());
}

Result<void> FontFacePreviewPanel::UpdateFaces(const EditedFontFile& file) noexcept {
    // 하위 face가 하나면 고를 것이 없다.
    if (file.faces.Size() <= 1) {
        faceBox_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    // 이름이 같은 face가 있을 수 있어 번호를 앞에 둔다.
    Array<String> names(allocator_);
    Array<StringView> views(allocator_);
    for (usize index = 0; index < file.faces.Size(); ++index) {
        const text::FontFaceInfo& face = file.faces[index];
        auto name =
            TryFormat(allocator_, "{}: {} {}", index, face.family.View(), face.style.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = names.TryPushBack(Move(name.Value())); !added) {
            return added;
        }
    }

    for (const String& name : names) {
        if (auto added = views.TryPushBack(name.View()); !added) {
            return added;
        }
    }

    bool isSame = faceBox_->OptionCount() == views.Size();
    for (usize index = 0; isSame && index < views.Size(); ++index) {
        isSame = faceBox_->OptionAt(index) == views[index];
    }

    Result<void> ready = isSame ? Result<void>::Success() : faceBox_->SetOptions(views.View());
    if (ready && faceBox_->SelectedIndex() != subFace_) {
        ready = faceBox_->Select(subFace_);
    }

    faceBox_->SetVisibility(ui::Visibility::Visible);
    return ready;
}

Result<void> FontFacePreviewPanel::UpdateRow(FontFacePreviewRow row, const text::FontFaceDesc& desc,
                                             bool showsName) noexcept {
    const usize index = static_cast<usize>(row);
    Row& shown = rows_[index];
    text::FontFaceDesc fixed = desc;
    fixed.distanceField.isFixed = true;
    fixed.distanceField.fixedRaster = FontFacePreviewRaster(row, desc.distanceField);
    if (auto set = args_.source->SetRow(shown.font, fixed); !set) {
        return set;
    }

    const Text label =
        FontFacePreviewRowLabel(row, fixed.distanceField.fixedRaster.distanceFieldPpem);
    if (!shown.sample) {
        auto name = ui::MakePlainLabel(allocator_, shaper_, label, ui::NormalFontSize);
        auto sample = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!name || !sample) {
            return Result<void>::Failure(!name ? name.Error() : sample.Error());
        }

        const uint32 at = static_cast<uint32>(index);
        if (auto added = grid_->TryAddSlot(SharedPtr<ui::Element>(name.Value()),
                                           {.row = at, .vertical = ui::StackAlignment::Center});
            !added) {
            return added;
        }

        if (auto added =
                grid_->TryAddSlot(SharedPtr<ui::Element>(sample.Value()), {.column = 1, .row = at});
            !added) {
            (void)grid_->RemoveChild(*name.Value());
            return added;
        }

        shown.name = Move(name.Value());
        shown.sample = Move(sample.Value());
    } else if (showsName) {
        if (auto bound = ui::BindPlainLabel(*shown.name, shaper_, label, ui::NormalFontSize);
            !bound) {
            return bound;
        }
    }

    return BindSample(shown);
}

Result<void> FontFacePreviewPanel::BindSample(Row& row) noexcept {
    // 글자 둘레를 크기의 반만큼 띄운다(UE GetPreviewTextPadding).
    const float inset = static_cast<float>(size_) * 0.5f;
    const uint32 at = static_cast<uint32>(&row - rows_);
    if (auto placed = grid_->SetSlot(*row.sample, {.column = 1,
                                                   .row = at,
                                                   .padding = {inset, inset, inset, inset},
                                                   .vertical = ui::StackAlignment::Center});
        !placed) {
        return placed;
    }

    return row.sample->BindText(Text::FromValue(sampleText_.View()), sampleShaper_,
                                {.size = static_cast<float>(size_), .font = row.font});
}

void FontFacePreviewPanel::RebindSamples() noexcept {
    if (released_) {
        return;
    }

    for (usize index = 0; index < FontFacePreviewRowCount; ++index) {
        if ((shown_ & FontFacePreviewRowBit(RowAt(index))) == 0 || !rows_[index].sample) {
            continue;
        }

        if (auto bound = BindSample(rows_[index]); !bound) {
            Report(bound.Error());
            return;
        }
    }

    Report(ErrorCode::None);
}

void FontFacePreviewPanel::SetPreviewText(StringView value) noexcept {
    if (auto assigned = sampleText_.TryAssign(value); !assigned) {
        Report(assigned.Error());
        return;
    }

    RebindSamples();
}

void FontFacePreviewPanel::SetPreviewSize(int32 size) noexcept {
    const int32 clamped = math::Clamp(size, MinFontFacePreviewSize, MaxFontFacePreviewSize);
    if (sizeBox_ && !released_) {
        if (auto shown = sizeBox_->SetValue(static_cast<double>(clamped)); !shown) {
            Report(shown.Error());
        }
    }

    if (clamped != size_) {
        size_ = clamped;
        RebindSamples();
    }
}

void FontFacePreviewPanel::ToggleRow(FontFacePreviewRow row) noexcept {
    chosen_ ^= FontFacePreviewRowBit(row);
    RequestRefresh();
}

void FontFacePreviewPanel::SelectSubFace(int32 index) noexcept {
    if (index != subFace_) {
        subFace_ = index;
        RequestRefresh();
    }
}

void FontFacePreviewPanel::Report(ErrorCode error) noexcept {
    if (error != ErrorCode::None && error != reported_) {
        Log::Warning(LogEditorFont, "The font face preview could not be updated ({Error})",
                     ErrorCodeName(error));
    }

    reported_ = error;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
