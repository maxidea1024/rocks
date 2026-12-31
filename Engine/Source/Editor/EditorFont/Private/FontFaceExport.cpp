#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFaceExport.h"

#include "EditedFontFiles.h"
#include "EditorFontLog.h"
#include "FontFaceSource.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Import/ExportFileDialog.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// Docs/Design/Font 17.11절.
namespace rocks::editor {

namespace {

namespace font_face_export_file {

constexpr TextLiteral ExportTitleText = Loc("FontFaceEditor.Export.Title", "Export Font File");
constexpr TextLiteral ExportFilterText = Loc("FontFaceEditor.Export.Filter", "Font File");
constexpr TextLiteral ExportDoneText = Loc("FontFaceEditor.Export.Done", "{Name} was exported");
constexpr TextLiteral ExportFailedText =
    Loc("FontFaceEditor.Export.Failed", "The font file could not be exported");

// 글꼴 파일의 확장자다. 앞의 넷은 FontFileKind의 차례다.
constexpr StringView FontExtensions[] = {"ttf", "otf", "ttc", "otc"};

StringView KindExtension(text::FontFileKind kind) noexcept {
    return FontExtensions[static_cast<usize>(kind)];
}

// 파일 이름의 확장자가 글꼴의 것이면 그 소문자다. 아니면 비어 있다.
StringView KnownExtension(StringView file) noexcept {
    const auto extension = Path::Extension(file);
    if (!extension) {
        return {};
    }

    for (StringView known : FontExtensions) {
        if (extension.Value().ByteCount() == known.ByteCount() &&
            extension.Value().StartsWith(known)) {
            return known;
        }
    }

    return {};
}

// 에셋 이름(논리 경로의 끝)이다. 저장하지 않은 새 에셋은 만들 때의 경로다.
StringView AssetNameOf(const EditorPackageSet& packages, AssetId asset) noexcept {
    StringView path;
    if (const AssetIndex* index = packages.Index()) {
        if (const auto entry = index->FindById(asset)) {
            path = entry.Value()->path.View();
        }
    }

    if (const EditorPackageInfo* info = packages.Find(asset); path.IsEmpty() && info != nullptr) {
        path = info->logicalPath.View();
    }

    const auto name = Path::FileName(path, PathStyle::Posix);
    return name ? name.Value() : StringView{};
}

} // namespace font_face_export_file

} // namespace

using namespace font_face_export_file;

FontFaceExport::FontFaceExport(Allocator& allocator, const FontFaceExportArgs& args) noexcept
    : allocator_(allocator), args_(args) {
}

void FontFaceExport::Release() noexcept {
    // 열린 대화상자는 약한 고리로 돌아와 결과를 버린다.
    dialog_ = {};
    args_ = {};
}

bool FontFaceExport::CanExport() const noexcept {
    if (args_.document == nullptr || (dialog_ && dialog_->IsPending())) {
        return false;
    }

    const auto source = ReadFontFaceSource(*args_.document, args_.face);
    return source && !source.Value().IsEmpty();
}

Result<String> FontFaceExport::SuggestedFileName() const noexcept {
    if (args_.document == nullptr) {
        return Result<String>::Failure(ErrorCode::NotReady);
    }

    const auto source = ReadFontFaceSource(*args_.document, args_.face);
    if (!source || source.Value().IsEmpty()) {
        return Result<String>::Failure(source ? ErrorCode::NotFound : source.Error());
    }

    StringView extension;
    String recorded(allocator_);
    bool exists = false;
    if (args_.reimport != nullptr && args_.reimport->SourceFile(recorded, exists)) {
        extension = KnownExtension(recorded.View());
    }

    if (extension.IsEmpty()) {
        // 읽지 못하는 파일도 내보낼 수는 있다. 그때는 흔한 확장자다.
        const auto file = args_.files->Open(*args_.packages, args_.asset, source.Value());
        extension = KindExtension(file ? file.Value()->kind : text::FontFileKind::TrueType);
    }

    const StringView name = AssetNameOf(*args_.packages, args_.asset);
    return TryFormat(allocator_, "{}.{}", name.IsEmpty() ? StringView("Font") : name, extension);
}

void FontFaceExport::Request(const ui::Element& from) noexcept {
    if (!CanExport()) {
        return;
    }

    if (!dialog_) {
        auto made = SharedPtr<ExportFileDialog>::TryMake(allocator_, allocator_);
        if (!made) {
            NotifyFailed(made.Error());
            return;
        }

        dialog_ = Move(made.Value());
    }

    const auto name = SuggestedFileName();
    if (!name) {
        NotifyFailed(name.Error());
        return;
    }

    const auto extension = Path::Extension(name.Value().View());
    auto opened = ExportFileDialog::Open(
        dialog_, from,
        {.title = Text(ExportTitleText),
         .fileName = name.Value().View(),
         .filterName = Text(ExportFilterText),
         .extension = extension ? extension.Value() : StringView{}},
        ExportFileDialog::PickedCallback::CreateWeak(SharedFromThis(), &FontFaceExport::Finish));
    if (!opened) {
        NotifyFailed(opened.Error());
    }
}

void FontFaceExport::Finish(const Result<bool>& chosen, StringView file) noexcept {
    if (chosen && !chosen.Value()) {
        return;
    }

    const auto written = chosen ? WriteTo(file) : Result<void>::Failure(chosen.Error());
    if (written) {
        NotifyDone(file);
    } else {
        NotifyFailed(written.Error());
    }
}

Result<void> FontFaceExport::WriteTo(StringView path) const noexcept {
    // Directory는 드라이브의 루트를 잃는다("C:/x.ttf"가 "C:"가 된다).
    const auto folder = Path::Parent(path);
    const auto name = Path::FileName(path);
    if (!folder || !name || name.Value().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto source = ReadFontFaceSource(*args_.document, args_.face);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const EditorPackageInfo* const info = args_.packages->Find(args_.asset);
    if (source.Value().IsEmpty() || info == nullptr || info->store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<uint8> scratch(allocator_);
    const auto bytes = info->store->ReadTransientBulk(source.Value(), scratch);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    const auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator_,
                                             folder.Value(), name.Value(), bytes.Value());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFont, "'{File}' may be lost if the system stops now", path);
    }

    return Result<void>::Success();
}

void FontFaceExport::NotifyDone(StringView file) const noexcept {
    if (args_.window == nullptr) {
        return;
    }

    const auto name = Path::FileName(file);
    ui::NotificationInfo notice(allocator_);
    notice.text =
        Text::Format(ExportDoneText, {{"Name", Text::FromValue(name ? name.Value() : file)}});
    notice.defaultState = ui::NotificationCompletionState::Success;
    args_.window->Notify(Move(notice), false);
}

void FontFaceExport::NotifyFailed(ErrorCode error) const noexcept {
    Log::Error(LogEditorFont, "The font file could not be exported ({Error})",
               ErrorCodeName(error));
    if (args_.window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Text(ExportFailedText);
    notice.subText = Text::FromValue(ErrorCodeName(error));
    notice.defaultState = ui::NotificationCompletionState::Fail;
    args_.window->Notify(Move(notice), true);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
