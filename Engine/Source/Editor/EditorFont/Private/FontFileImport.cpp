#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFileImport.h"

#include "EditorFontLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/EditorImportChoice.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <FontTools/FontFaceImporter.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>
#include <UiCore/Element.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace font_file_import_file {

constexpr TextLiteral FileTitleText = Loc("FontEditor.Import.FileTitle", "Choose Font File");
constexpr TextLiteral PathTitleText =
    Loc("FontEditor.Import.PathTitle", "Choose Where to Create the Font Face");
constexpr TextLiteral AskFailedText =
    Loc("FontEditor.Import.AskFailed", "The font file could not be chosen ({Error}).");
constexpr TextLiteral ImportFailedText =
    Loc("FontEditor.Import.Failed", "{File} could not be imported to {Path}: {Reason}.");
constexpr TextLiteral PathTakenText =
    Loc("FontEditor.Import.PathTaken", "{Path} already exists. Choose another name.");
constexpr TextLiteral NotAssignedText =
    Loc("FontEditor.Import.NotAssigned",
        "{Path} was created, but the font changed in the meantime. Choose the new font face in the "
        "typeface entry.");
constexpr TextLiteral AssignFailedText =
    Loc("FontEditor.Import.AssignFailed",
        "{Path} was created, but it could not be used in the typeface entry ({Error}).");

// 이름이 글자로 시작하지 않는 파일의 앞에 붙인다.
constexpr StringView FaceNamePrefix = "Font";
constexpr usize FaceNameBytes = 64;

Text ErrorText(ErrorCode error) noexcept {
    return Text::FromValue(ErrorCodeName(error));
}

} // namespace font_file_import_file

} // namespace

using namespace font_file_import_file;

FontFileImport::FontFileImport(Allocator& allocator, FontFileImportArgs&& args) noexcept
    : allocator_(allocator), args_(Move(args)), file_(allocator) {
}

void FontFileImport::Release() noexcept {
    released_ = true;
    dialog_ = {};
    presenter_ = {};
    from_ = {};
    args_ = {};
}

void FontFileImport::SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    presenter_ = Move(presenter);
    dialog_ = {};
}

bool FontFileImport::CanRequest() const noexcept {
    return !released_ && args_.assets != nullptr && args_.dialogs && args_.assign.IsBound() &&
           args_.assets->CanImport() && (!dialog_ || !dialog_->IsPending());
}

Result<void> FontFileImport::EnsureDialog() noexcept {
    if (dialog_) {
        return Result<void>::Success();
    }

    auto dialog =
        SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, args_.assets->Importers(),
                                             &args_.assets->Packages().Registry().Types());
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog.Value()->SetOnPicked(
        ImportFileDialog::PickedCallback::CreateWeak(SharedFromThis(), &FontFileImport::OnPicked));
    if (presenter_.IsBound()) {
        dialog.Value()->SetPresenter(Move(presenter_));
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void FontFileImport::Request(const SharedPtr<ui::Element>& from,
                             const TypefaceEntryRef& entry) noexcept {
    if (!CanRequest() || !from) {
        return;
    }

    from_ = WeakPtr<ui::Element>(from);
    entry_ = entry;
    Result<void> opened = EnsureDialog();
    if (opened) {
        // 처음 폴더는 마지막에 고른 폴더다.
        opened = ImportFileDialog::Open(
            dialog_, *from,
            {.title = Text(FileTitleText), .outputType = ObjectTypeIdOf<FontFace>()});
    }

    if (!opened) {
        Log::Error(LogEditorFont, "The font file dialog could not open ({Error})",
                   ErrorCodeName(opened.Error()));
        ShowError(Text::Format(AskFailedText, {{"Error", ErrorText(opened.Error())}}));
    }
}

void FontFileImport::OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    if (released_) {
        return;
    }

    if (chosen && (!chosen.Value() || files.IsEmpty())) {
        return;
    }

    Result<void> asked = chosen ? AskPath(files[0].View()) : Result<void>::Failure(chosen.Error());
    if (!asked) {
        Log::Error(LogEditorFont, "The font file could not be chosen ({Error})",
                   ErrorCodeName(asked.Error()));
        ShowError(Text::Format(AskFailedText, {{"Error", ErrorText(asked.Error())}}));
    }
}

Result<void> FontFileImport::AskPath(StringView file) noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    if (!from) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto kept = file_.TryAssign(file); !kept) {
        return kept;
    }

    const auto stem = Path::BaseFileName(file);
    StringBuilder<FaceNameBytes> clean(allocator_);
    if (auto cleaned =
            AppendCleanNameComponent(stem ? stem.Value() : StringView(), FaceNamePrefix, clean);
        !cleaned) {
        return Result<void>::Failure(cleaned.Error());
    }

    String folder(allocator_);
    String name(allocator_);
    if (auto suggested = SuggestSiblingAssetPath(*args_.assets, args_.font, {.stem = clean.View()},
                                                 folder, name);
        !suggested) {
        return suggested;
    }

    return args_.dialogs->AskPath(
        *from,
        {.title = Text(PathTitleText),
         .mode = PathPickerMode::AssetName,
         .defaultFolder = folder.View(),
         .defaultName = name.View()},
        PathDialogCallback::CreateWeak(SharedFromThis(), &FontFileImport::OnPathChosen));
}

void FontFileImport::OnPathChosen(StringView path) noexcept {
    (void)ImportTo(file_.View(), path);
}

bool FontFileImport::ImportTo(StringView file, StringView path) noexcept {
    if (released_ || args_.assets == nullptr) {
        return false;
    }

    // Font는 이미 있으므로 짝 Font를 만들지 않는다.
    const reflection_text::TextAssignment options[] = {{.path = "createFont", .value = "No"}};
    AssetOperationReport report(allocator_);
    if (auto imported = args_.assets->Import(
            file, path, {.importer = FontFaceImporterName, .options = options}, report);
        !imported) {
        Log::Error(LogEditorFont,
                   "The font file '{File}' could not be imported to '{Path}' ({Error}, "
                   "{Diagnostic})",
                   file, path, ErrorCodeName(imported.Error()),
                   StringView(AssetDiagnosticName(report.diagnostic.code)));
        ShowError(imported.Error() == ErrorCode::AlreadyExists
                      ? Text::Format(PathTakenText, {{"Path", Text::FromValue(path)}})
                      : Text::Format(ImportFailedText,
                                     {{"File", Text::FromValue(file)},
                                      {"Path", Text::FromValue(path)},
                                      {"Reason", ImportFailureReasonText(
                                                     imported.Error(), report.diagnostic.code)}}));
        return false;
    }

    (void)LogImportWarnings(file, report.warnings.View());
    EditorPackageSet& packages = args_.assets->Packages();
    const auto package = packages.Open(report.id);
    const auto face =
        package ? packages.Registry().FindChild(packages.Access(), package.Value(), StringView())
                : Result<ObjectHandle>::Failure(package.Error());
    const Result<void> assigned =
        face ? args_.assign.Execute(entry_, face.Value()) : Result<void>::Failure(face.Error());
    if (!assigned) {
        Log::Warning(LogEditorFont,
                     "The font face '{Path}' was created but not assigned to its typeface entry "
                     "({Error})",
                     path, ErrorCodeName(assigned.Error()));
        // entry가 바뀐 것은 사용자가 이어서 고르면 된다. 그 밖은 오류를 보인다.
        ShowError(face && assigned.Error() == ErrorCode::NotFound
                      ? Text::Format(NotAssignedText, {{"Path", Text::FromValue(path)}})
                      : Text::Format(AssignFailedText, {{"Path", Text::FromValue(path)},
                                                        {"Error", ErrorText(assigned.Error())}}));
        return false;
    }

    if (args_.kinds != nullptr && args_.kinds->CanOpen(ObjectTypeIdOf<FontFace>())) {
        // 실패는 여는 쪽이 알린다.
        (void)args_.kinds->Open(ObjectTypeIdOf<FontFace>(), report.id);
    }

    return true;
}

void FontFileImport::ShowError(Text&& message) noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    const auto shown = from && args_.dialogs ? args_.dialogs->ShowError(*from, Move(message))
                                             : Result<void>::Failure(ErrorCode::NotReady);
    if (!shown) {
        Log::Warning(LogEditorFont,
                     "The font import error could not be shown in a dialog ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
