#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPageFiles.h"

#include "EditorFontLog.h"
#include "FontAssetName.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiCore/Element.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_page_files_file {

constexpr TextLiteral ExportTitleText =
    Loc("FontEditor.PageFiles.ExportTitle", "Export Texture Pages");
constexpr TextLiteral UpdateTitleText =
    Loc("FontEditor.PageFiles.UpdateTitle", "Update Texture Pages");
constexpr TextLiteral ImageFilterText = Loc("FontEditor.PageFiles.Filter", "Images");
constexpr TextLiteral ReplaceText =
    Loc("FontEditor.PageFiles.Replace",
        "{Count, plural, one {# file already exists} other {# files already exist}} in this "
        "folder. Do you want to replace them?");
constexpr TextLiteral ExportedText =
    Loc("FontEditor.PageFiles.Exported",
        "{Count, plural, one {# texture page was exported} other {# texture pages were exported}}");
constexpr TextLiteral UpdatedText =
    Loc("FontEditor.PageFiles.Updated",
        "{Count, plural, one {# texture page was updated} other {# texture pages were updated}}");
constexpr TextLiteral ExportFailedText =
    Loc("FontEditor.PageFiles.ExportFailed", "{File} could not be written ({Error}).");
constexpr TextLiteral UpdateFailedText =
    Loc("FontEditor.PageFiles.UpdateFailed", "The texture pages could not be updated ({Error}).");
constexpr TextLiteral ExportNotReadyText = Loc(
    "FontEditor.PageFiles.ExportNotReady", "The texture pages could not be exported ({Error}).");
constexpr TextLiteral FileNotFoundText =
    Loc("FontEditor.PageFiles.NotFound", "{File} was not found. No texture pages were changed.");
constexpr TextLiteral UnreadableText =
    Loc("FontEditor.PageFiles.Unreadable",
        "{File} is not a PNG or TGA image that can be read. No texture pages were changed.");
constexpr TextLiteral WrongSizeText =
    Loc("FontEditor.PageFiles.WrongSize",
        "{File} is {Width} x {Height} pixels, but the page is {PageWidth} x {PageHeight}. No "
        "texture pages were changed.");
constexpr TextLiteral NoAlphaText =
    Loc("FontEditor.PageFiles.NoAlpha",
        "{File} has no transparency. The characters of a page are in its alpha channel. No texture "
        "pages were changed.");

// 그림 파일의 크기 상한이다. 페이지는 가장 커도 8192 x 8192 화소다.
constexpr uint64 MaxImageBytes = 1024ull * 1024 * 1024;
constexpr StringView ImageExtensions[] = {"png", "tga"};

Text FileText(StringView path) noexcept {
    const auto name = Path::FileName(path);
    return Text::FromValue(name ? name.Value() : path);
}

Text ErrorText(ErrorCode error) noexcept {
    return Text::FromValue(ErrorCodeName(error));
}

// 살필 수 없는 파일은 없는 것으로 본다. 쓰거나 읽을 때 까닭이 나온다.
bool FileExists(StringView path) noexcept {
    bool exists = false;
    const auto looked =
        platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
    return looked && exists;
}

} // namespace font_page_files_file

} // namespace

using namespace font_page_files_file;

FontPageFiles::FontPageFiles(Allocator& allocator, FontPageFilesArgs&& args) noexcept
    : allocator_(allocator), args_(Move(args)), pages_(allocator), exports_(allocator),
      question_(allocator) {
}

FontPageFiles::~FontPageFiles() noexcept {
    Release();
}

void FontPageFiles::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    question_.Cancel();
    folders_ = {};
    files_ = {};
    from_ = {};
    exports_.Clear();
    pages_.Clear();
    args_ = {};
}

bool FontPageFiles::CanExport() const noexcept {
    return !released_ && args_.document != nullptr && !question_.IsOpen() &&
           !(folders_ && folders_->IsPending()) && !(files_ && files_->IsPending());
}

bool FontPageFiles::CanUpdate() const noexcept {
    return CanExport() && !args_.document->IsReadOnly();
}

void FontPageFiles::SetFolderPresenter(FolderDialog::Presenter&& presenter) noexcept {
    if (!folders_) {
        auto made = SharedPtr<FolderDialog>::TryMake(allocator_, allocator_);
        if (!made) {
            return;
        }

        folders_ = Move(made.Value());
    }

    folders_->SetPresenter(Move(presenter));
}

void FontPageFiles::SetFilePresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    if (!files_) {
        auto made = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, nullptr, nullptr);
        if (!made) {
            return;
        }

        files_ = Move(made.Value());
    }

    files_->SetPresenter(Move(presenter));
}

Result<void> FontPageFiles::OpenFolder(const Text& title,
                                       void (FontPageFiles::*picked)(StringView)) noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    if (!from) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!folders_) {
        auto made = SharedPtr<FolderDialog>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        folders_ = Move(made.Value());
    }

    isExport_ = picked == &FontPageFiles::ExportTo;
    return FolderDialog::Open(folders_, *from, title,
                              FolderDialog::PickedCallback::CreateWeakLambda(
                                  SharedFromThis(), [this, picked](const Result<bool>& chosen,
                                                                   StringView folder) noexcept {
                                      if (!chosen) {
                                          Log::Error(LogEditorFont,
                                                     "The folder dialog failed ({Error})",
                                                     ErrorCodeName(chosen.Error()));
                                          ShowPickFailure(chosen.Error());
                                      } else if (chosen.Value()) {
                                          (this->*picked)(folder);
                                      }
                                  }));
}

void FontPageFiles::ShowPickFailure(ErrorCode error) noexcept {
    ShowError(Text(isExport_ ? ExportTitleText : UpdateTitleText),
              Text::Format(isExport_ ? ExportNotReadyText : UpdateFailedText,
                           {{"Error", ErrorText(error)}}));
}

Result<void> FontPageFiles::OpenFile() noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    if (!from) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!files_) {
        auto made = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, nullptr, nullptr);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        files_ = Move(made.Value());
    }

    isExport_ = false;
    files_->SetOnPicked(ImportFileDialog::PickedCallback::CreateWeakLambda(
        SharedFromThis(), [this](const Result<bool>& chosen, Span<const String> files) noexcept {
            if (!chosen) {
                Log::Error(LogEditorFont, "The image file dialog failed ({Error})",
                           ErrorCodeName(chosen.Error()));
                ShowPickFailure(chosen.Error());
            } else if (chosen.Value() && !files.IsEmpty()) {
                UpdateFromFile(files[0].View());
            }
        }));
    // 페이지를 내보낸 폴더에서 시작한다. 여기서 고른 적이 있으면 그 폴더다.
    const bool hasOwnFolder = !files_->LastDirectory().IsEmpty();
    return ImportFileDialog::Open(
        files_, *from,
        {.title = Text(UpdateTitleText),
         .directory = !hasOwnFolder && folders_ ? folders_->LastFolder() : StringView{},
         .extensions = ImageExtensions,
         .filterName = Text(ImageFilterText)});
}

void FontPageFiles::RequestExport(const SharedPtr<ui::Element>& from, ObjectHandle page) noexcept {
    if (!CanExport() || !from) {
        return;
    }

    from_ = WeakPtr<ui::Element>(from);
    page_ = page;
    if (const auto opened = OpenFolder(Text(ExportTitleText), &FontPageFiles::ExportTo); !opened) {
        ShowError(Text(ExportTitleText),
                  Text::Format(ExportNotReadyText, {{"Error", ErrorText(opened.Error())}}));
    }
}

void FontPageFiles::RequestUpdate(const SharedPtr<ui::Element>& from, ObjectHandle page) noexcept {
    if (!CanUpdate() || !from) {
        return;
    }

    from_ = WeakPtr<ui::Element>(from);
    page_ = page;
    const auto opened = page.IsNull()
                            ? OpenFolder(Text(UpdateTitleText), &FontPageFiles::UpdateFromFolder)
                            : OpenFile();
    if (!opened) {
        ShowError(Text(UpdateTitleText),
                  Text::Format(UpdateFailedText, {{"Error", ErrorText(opened.Error())}}));
    }
}

Result<void> FontPageFiles::ReadChosen(Array<uint32>& chosen) noexcept {
    if (released_ || args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto read = ReadFontPages(args_.document->History(), *args_.packages, args_.font, pages_);
        !read) {
        return read;
    }

    for (usize at = 0; at < pages_.Size(); ++at) {
        const ObjectHandle texture = pages_[at].texture;
        if (texture.IsNull() || (!page_.IsNull() && texture != page_)) {
            continue;
        }

        if (auto added = chosen.TryPushBack(static_cast<uint32>(at)); !added) {
            return added;
        }
    }

    return chosen.IsEmpty() ? Result<void>::Failure(ErrorCode::NotFound) : Result<void>::Success();
}

Result<void> FontPageFiles::ListExports(StringView folder, usize& existing) noexcept {
    Array<uint32> chosen(allocator_);
    if (auto read = ReadChosen(chosen); !read) {
        return read;
    }

    const StringView font = FontAssetName(*args_.packages, args_.asset);
    for (const uint32 page : chosen) {
        const auto name = FontPageFileName(allocator_, font, page);
        auto path = name ? Path::Combine(allocator_, folder, name.Value().View())
                         : Result<String>::Failure(name.Error());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        existing += FileExists(path.Value().View()) ? 1u : 0u;
        if (auto added = exports_.TryPushBack(PageFile{page, Move(path.Value())}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void FontPageFiles::ExportTo(StringView folder) noexcept {
    exports_.Clear();
    usize existing = 0;
    Result<void> listed = ListExports(folder, existing);
    if (listed && existing == 0) {
        WriteExports();
        return;
    }

    if (listed) {
        const SharedPtr<ui::Element> from = from_.Lock();
        listed = from
                     ? question_.Open(*from, args_.shaper,
                                      {.title = Text(ExportTitleText),
                                       .message = Text::Format(ReplaceText, {{"Count", existing}})},
                                      EditorQuestion::Answer::CreateWeakLambda(
                                          SharedFromThis(),
                                          [this](ui::AppReturnType answer) noexcept {
                                              if (answer == ui::AppReturnType::Yes) {
                                                  WriteExports();
                                              }
                                          }))
                     : Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!listed) {
        ShowError(Text(ExportTitleText),
                  Text::Format(ExportNotReadyText, {{"Error", ErrorText(listed.Error())}}));
    }
}

void FontPageFiles::WriteExports() noexcept {
    const Array<PageFile> files = Move(exports_);
    exports_ = Array<PageFile>(allocator_);
    for (const PageFile& file : files) {
        const auto written =
            ExportFontPage(allocator_, *args_.packages, pages_[file.page], file.path.View());
        if (!written) {
            Log::Error(LogEditorFont, "The font page '{File}' could not be written ({Error})",
                       file.path.View(), ErrorCodeName(written.Error()));
            ShowError(Text(ExportTitleText),
                      Text::Format(ExportFailedText, {{"File", FileText(file.path.View())},
                                                      {"Error", ErrorText(written.Error())}}));
            return;
        }
    }

    Notify(Text::Format(ExportedText, {{"Count", files.Size()}}));
}

Result<void> FontPageFiles::ReadUpdate(StringView path, uint32 page, Array<FontPageUpdate>& updates,
                                       Text& problem) const noexcept {
    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (auto read =
            ReadWholeFile(platform::PhysicalFileSystem(), path, MaxImageBytes, bytes, existed);
        !read) {
        return read;
    }

    if (!existed) {
        problem = Text::Format(FileNotFoundText, {{"File", FileText(path)}});
        return Result<void>::Success();
    }

    const FontPageShape& shape = pages_[page].shape;
    FontPageUpdate update(allocator_);
    update.page = page;
    const auto check = DecodeFontPage(allocator_, bytes.View(), path, shape, update.pixels);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    switch (check.Value().problem) {
    case FontPageFileProblem::None:
        return updates.TryPushBack(Move(update));
    case FontPageFileProblem::Unreadable:
        problem = Text::Format(UnreadableText, {{"File", FileText(path)}});
        break;
    case FontPageFileProblem::WrongSize:
        problem = Text::Format(WrongSizeText, {{"File", FileText(path)},
                                               {"Width", check.Value().width},
                                               {"Height", check.Value().height},
                                               {"PageWidth", shape.width},
                                               {"PageHeight", shape.height}});
        break;
    case FontPageFileProblem::NoAlpha:
        problem = Text::Format(NoAlphaText, {{"File", FileText(path)}});
        break;
    }

    return Result<void>::Success();
}

void FontPageFiles::UpdateFromFile(StringView file) noexcept {
    Array<uint32> chosen(allocator_);
    Array<FontPageUpdate> updates(allocator_);
    Text problem;
    Result<void> read = ReadChosen(chosen);
    if (read) {
        read = ReadUpdate(file, chosen[0], updates, problem);
    }

    Apply(Move(updates), read, Move(problem));
}

Result<String> FontPageFiles::FindUpdate(StringView folder, uint32 page,
                                         Text& problem) const noexcept {
    const StringView font = FontAssetName(*args_.packages, args_.asset);
    for (const StringView extension : ImageExtensions) {
        const auto name = FontPageFileName(allocator_, font, page, extension);
        auto path = name ? Path::Combine(allocator_, folder, name.Value().View())
                         : Result<String>::Failure(name.Error());
        if (!path || FileExists(path.Value().View())) {
            return path;
        }

        if (problem.IsEmpty()) {
            problem = Text::Format(FileNotFoundText, {{"File", FileText(path.Value().View())}});
        }
    }

    return Result<String>::Success(String(allocator_));
}

void FontPageFiles::UpdateFromFolder(StringView folder) noexcept {
    Array<uint32> chosen(allocator_);
    Array<FontPageUpdate> updates(allocator_);
    Text problem;
    Result<void> read = ReadChosen(chosen);
    // 하나라도 잘못이면 멈춘다. 모두 읽은 뒤에 한꺼번에 고친다.
    for (usize at = 0; read && problem.IsEmpty() && at < chosen.Size(); ++at) {
        Text missing;
        const auto path = FindUpdate(folder, chosen[at], missing);
        if (!path) {
            read = Result<void>::Failure(path.Error());
        } else if (path.Value().IsEmpty()) {
            problem = Move(missing);
        } else {
            read = ReadUpdate(path.Value().View(), chosen[at], updates, problem);
        }
    }

    Apply(Move(updates), read, Move(problem));
}

void FontPageFiles::Apply(Array<FontPageUpdate>&& updates, const Result<void>& read,
                          Text&& problem) noexcept {
    if (!problem.IsEmpty()) {
        ShowError(Text(UpdateTitleText), Move(problem));
        return;
    }

    const usize count = updates.Size();
    const auto updated = read ? UpdateFontPages(args_.document->History(), *args_.packages,
                                                pages_.View(), Move(updates))
                              : Result<void>::Failure(read.Error());
    if (!updated) {
        Log::Error(LogEditorFont, "The font pages could not be updated ({Error})",
                   ErrorCodeName(updated.Error()));
        ShowError(Text(UpdateTitleText),
                  Text::Format(UpdateFailedText, {{"Error", ErrorText(updated.Error())}}));
        return;
    }

    Notify(Text::Format(UpdatedText, {{"Count", count}}));
}

void FontPageFiles::Notify(Text&& message) const noexcept {
    if (args_.window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Move(message);
    notice.defaultState = ui::NotificationCompletionState::Success;
    args_.window->Notify(Move(notice), false);
}

void FontPageFiles::ShowError(const Text& title, Text&& message) const noexcept {
    if (args_.window != nullptr) {
        args_.window->ShowError(title, message);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
