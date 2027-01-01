#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontBakeDialog.h"

#include "EditorFontLog.h"
#include "FontBakeIssueText.h"
#include "FontFileCell.h"
#include "FontIssueLine.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFont/FontBakeSettings.generated.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Inspector/InspectorValueIconButton.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/TextShaper.h>

// Docs/Design/Font 17.6절.
namespace rocks::editor {

namespace {

namespace font_bake_dialog_file {

constexpr TextLiteral TitleText = Loc("FontEditor.Bake.Title", "Bake Settings");
constexpr TextLiteral BakeText = Loc("FontEditor.Bake.Bake", "Bake");
constexpr TextLiteral BakeToolTipText =
    Loc("FontEditor.Bake.BakeToolTip", "Draw the characters into texture pages");
constexpr TextLiteral FontFileText = Loc("FontEditor.Bake.FontFile", "Font File");
constexpr TextLiteral FontFileToolTipText =
    Loc("FontEditor.Bake.FontFileToolTip", "The font file whose characters are baked.");
constexpr TextLiteral NoFileText = Loc("FontEditor.Bake.NoFile", "None");
constexpr TextLiteral BrowseToolTipText =
    Loc("FontEditor.Bake.BrowseToolTip", "Choose a font file.");
constexpr TextLiteral BrowseTitleText = Loc("FontEditor.Bake.BrowseTitle", "Choose Font File");
constexpr TextLiteral FileNeededText =
    Loc("FontEditor.Bake.FileNeeded", "Choose a font file to bake.");
constexpr TextLiteral FileMissingText =
    Loc("FontEditor.Bake.FileMissing", "{Path} was not found. Choose a font file.");
constexpr TextLiteral PickFailedText =
    Loc("FontEditor.Bake.PickFailed", "The font file could not be chosen ({Error}).");
constexpr TextLiteral EditedPagesText =
    Loc("FontEditor.Bake.EditedPages",
        "Some texture pages were edited after baking. Baking again replaces those edits.");

constexpr StringView SourceCategory = "Source";
constexpr ui::VectorImageKey BrowseIcon = ui::VectorImageKey::FromPath("Common/FolderOpen");
// 설정의 행이 이름까지 보이고 묶음 넷이 한눈에 드는 크기다. 넘치면 격자가 스크롤한다.
constexpr float ContentWidth = 520.0f;
constexpr float ContentHeight = 560.0f;

// 대화상자의 내용이다. 닫은 창이 빠질 때까지 세부 보기의 코드를 붙잡는다.
class FontBakeContent final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(FontBakeContent, ui::SizeBox)

public:
    FontBakeContent(Allocator& allocator, const ModuleLease& lease) noexcept
        : SizeBox(allocator), lease_(lease) {
    }

private:
    ModuleLease lease_;
};

} // namespace font_bake_dialog_file

} // namespace

using namespace font_bake_dialog_file;

FontBakeDialog::FontBakeDialog(Allocator& allocator) noexcept
    : allocator_(allocator), file_(allocator) {
}

FontBakeDialog::~FontBakeDialog() noexcept {
    ReleaseContent();
}

Result<void> FontBakeDialog::Open(const ui::Element& from, const FontBakeDialogArgs& args,
                                  BakeCallback&& bake) noexcept {
    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.details == nullptr || args.details->assets == nullptr || !args.details->shaper ||
        args.extensions == nullptr || !args.files) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> opened = Build(args);
    if (opened) {
        opened = dialog_->Show(from, ui::CustomDialog::ClosedCallback::CreateWeak(
                                         SharedFromThis(), &FontBakeDialog::Finish));
    }

    if (!opened) {
        ReleaseContent();
        return opened;
    }

    bake_ = Move(bake);
    return Result<void>::Success();
}

Result<void> FontBakeDialog::Build(const FontBakeDialogArgs& args) noexcept {
    files_ = args.files;
    fileExists_ = args.sourceExists;
    isRecordedFile_ = !args.source.IsEmpty();
    hasEditedPages_ = args.hasEditedPages;
    if (auto kept = file_.TryAssign(args.source); !kept) {
        return kept;
    }

    auto document = UniquePtr<FontBakeDocument>::TryMake(allocator_, allocator_);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    document_ = Move(document.Value());
    TypeRegistry& types = args.details->assets->Packages().Registry().Types();
    if (auto started = document_->Start(types, args.options); !started) {
        // 문서가 서지 않았다. 놓을 때 부르지 않는다.
        document_.Reset();
        return started;
    }

    layouts_[0] = {.type = ObjectTypeIdOf<FontBakeSettings>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       this, &FontBakeDialog::Customize)};
    AssetDetailsArgs details = *args.details;
    details.document = &document_->Document();
    details.commands = &document_->Commands();
    details.object = document_->Settings();
    details.instanceLayouts = layouts_;
    details.emptyText = {};
    details.customFilter = {};
    auto made = args.extensions->MakeAssetDetails(details);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    details_ = Move(made.Value());
    if (auto built = BuildDialog(args); !built) {
        return built;
    }

    if (auto heard = document_->Document().AddListener(*this); !heard) {
        return heard;
    }

    listens_ = true;
    return UpdateState();
}

Result<void> FontBakeDialog::BuildDialog(const FontBakeDialogArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.details->shaper;
    auto line = SharedPtr<FontIssueLine>::TryMake(allocator_, allocator_, shaper);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto content = SharedPtr<FontBakeContent>::TryMake(allocator_, allocator_, details_.lease);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper);
    if (!line || !column || !content || !dialog) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    line_ = Move(line.Value());
    Result<void> built = line_->Initialize();
    if (built) {
        built = column.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = column.Value()->TryAddSlot(details_.element, ui::Fill(1.0f));
    }

    if (built) {
        built = column.Value()->TryAddSlot(SharedPtr<ui::Element>(line_), ui::Auto);
    }

    if (built) {
        built = content.Value()->SetWidthOverride(ContentWidth);
    }

    if (built) {
        built = content.Value()->SetHeightOverride(ContentHeight);
    }

    if (built) {
        built = content.Value()->TryAddChild(SharedPtr<ui::Element>(column.Value()));
    }

    if (!built) {
        return built;
    }

    // 순서는 BakeButton·CancelButton이다.
    ui::CustomDialogButton buttons[] = {
        {.text = Text(BakeText),
         .toolTip = Text(BakeToolTipText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    dialog_ = Move(dialog.Value());
    // 격자가 스스로 스크롤한다.
    return dialog_->Initialize({.title = Text(TitleText),
                                .content = SharedPtr<ui::Element>(content.Value()),
                                .buttons = buttons,
                                .useScrollBox = false,
                                .uniformButtons = true});
}

bool FontBakeDialog::IsOpen() const noexcept {
    return dialog_ && dialog_->IsOpen();
}

void FontBakeDialog::Close() noexcept {
    if (IsOpen()) {
        // 닫지 못한 까닭은 대화상자가 남긴다.
        (void)dialog_->Close();
    }
}

const FontIssueNotes& FontBakeDialog::Shown() const noexcept {
    return line_->Shown();
}

Result<void> FontBakeDialog::Customize(InspectorLayoutBuilder& layout) noexcept {
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    InspectorCustomRow row;
    row.tag = "FontFile";
    row.name = Text(FontFileText);
    row.filterText = Text(FontFileText);
    row.toolTip = Text(FontFileToolTipText);
    row.makeValue = InspectorRowFactory::CreateRaw(this, &FontBakeDialog::MakeFileValue);
    return layout.AddCustomRow(SourceCategory, Move(row));
}

Result<SharedPtr<ui::Element>> FontBakeDialog::MakeFileValue(Allocator& allocator) noexcept {
    auto browse = MakeValueIconButton(
        allocator, rowUi_.shaper, BrowseIcon, Text(BrowseToolTipText),
        Delegate<void()>::CreateWeak(SharedFromThis(), &FontBakeDialog::Browse));
    if (!browse) {
        return Result<SharedPtr<ui::Element>>::Failure(browse.Error());
    }

    const auto name = Path::FileName(file_.View());
    const SharedPtr<ui::Button> buttons[] = {browse.Value()};
    if (file_.IsEmpty()) {
        return MakeFontFileCell(allocator, rowUi_, Text(NoFileText), Text(FileNeededText), buttons);
    }

    return MakeFontFileCell(allocator, rowUi_, Text::FromValue(name ? name.Value() : file_.View()),
                            Text::FromValue(file_.View()), buttons);
}

void FontBakeDialog::Browse() noexcept {
    if (!IsOpen()) {
        return;
    }

    pickError_ = ErrorCode::None;
    files_->SetOnPicked(
        ImportFileDialog::PickedCallback::CreateWeak(SharedFromThis(), &FontBakeDialog::OnPicked));
    // Directory는 드라이브의 루트를 잃는다("C:/x.ttf"가 "C:"가 된다).
    const auto folder = Path::Parent(file_.View());
    const auto opened = ImportFileDialog::Open(files_, *dialog_,
                                               {.title = Text(BrowseTitleText),
                                                .directory = folder ? folder.Value() : StringView{},
                                                .outputType = ObjectTypeIdOf<Font>()});
    if (!opened) {
        ShowPickFailure(opened.Error());
    }
}

void FontBakeDialog::OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    if (!IsOpen() || (chosen && (!chosen.Value() || files.IsEmpty()))) {
        return;
    }

    const auto taken =
        chosen ? SetFontFile(files[0].View()) : Result<void>::Failure(chosen.Error());
    if (!taken) {
        ShowPickFailure(taken.Error());
    }
}

void FontBakeDialog::ShowPickFailure(ErrorCode error) noexcept {
    Log::Error(LogEditorFont, "The font file could not be chosen ({Error})", ErrorCodeName(error));
    pickError_ = error;
    if (const auto updated = UpdateState(); !updated) {
        Log::Error(LogEditorFont, "The bake settings could not be checked ({Error})",
                   ErrorCodeName(updated.Error()));
    }
}

Result<void> FontBakeDialog::SetFontFile(StringView path) noexcept {
    // 같은 파일을 다시 골라도 새로 고른 것이다. 기록된 루트가 아니라 그 경로에서 읽는다.
    if (auto kept = file_.TryAssign(path); !kept) {
        return kept;
    }

    isRecordedFile_ = false;
    pickError_ = ErrorCode::None;
    bool exists = false;
    const auto looked =
        platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
    fileExists_ = looked && exists;
    refresh_.Request();
    return document_ ? UpdateState() : Result<void>::Success();
}

void FontBakeDialog::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    if (const auto updated = UpdateState(); !updated) {
        Log::Warning(LogEditorFont, "The bake settings could not be checked ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

Result<void> FontBakeDialog::UpdateState() noexcept {
    const auto issue = document_->Check();
    if (!issue) {
        return Result<void>::Failure(issue.Error());
    }

    const bool isWrong = issue.Value().kind != PrebakedFontOptionIssue::Kind::None;
    FontIssueNotes notes;
    if (pickError_ != ErrorCode::None) {
        // 앞에서 고른 파일은 그대로이므로 굽는 데는 지장이 없다.
        notes.Add(
            Text::Format(PickFailedText, {{"Error", Text::FromValue(ErrorCodeName(pickError_))}}),
            true);
    }

    if (file_.IsEmpty()) {
        // 처음 여는 창이다. 아직 잘못한 것이 없다.
        notes.Add(Text(FileNeededText), false);
    } else if (!fileExists_) {
        notes.Add(Text::Format(FileMissingText, {{"Path", Text::FromValue(file_.View())}}), true);
    }

    if (isWrong) {
        notes.Add(FontBakeIssueText(issue.Value()), true);
    }

    const bool canBake = fileExists_ && !isWrong;
    if (canBake && hasEditedPages_) {
        notes.Add(Text(EditedPagesText), false);
    }

    const auto shown = line_->Show(notes);
    return shown ? dialog_->SetButtonEnabled(static_cast<usize>(BakeButton), canBake)
                 : Result<void>::Failure(shown.Error());
}

void FontBakeDialog::Finish(int32 result) noexcept {
    BakeCallback bake = Move(bake_);
    bake_ = {};
    if (result != BakeButton) {
        ReleaseContent();
        return;
    }

    FontBakeAssignments chosen(allocator_);
    const auto written = document_->Write(chosen);
    ReleaseContent();
    // 받는 쪽이 이 창을 놓을 수 있다.
    const SharedPtr<FontBakeDialog> self = SharedFromThis();
    bake.ExecuteIfBound(written ? Result<FontBakeChoice>::Success(
                                      {.source = isRecordedFile_ ? StringView{} : file_.View(),
                                       .options = chosen.items.View()})
                                : Result<FontBakeChoice>::Failure(written.Error()));
}

void FontBakeDialog::ReleaseContent() noexcept {
    if (listens_) {
        document_->Document().RemoveListener(*this);
        listens_ = false;
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    // 보기가 문서를 놓은 뒤다.
    document_.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
