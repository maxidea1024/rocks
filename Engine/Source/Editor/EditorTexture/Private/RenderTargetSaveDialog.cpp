#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetSaveDialog.h"

#include "EditorTextureLog.h"
#include "RenderTargetPixels.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiCore/Element.h>
#include <UiCore/UiHostServices.h>

// Docs/Design/RenderTargetTexture.ko.md 8.2절.
namespace rocks::editor {

namespace {

constexpr TextLiteral SaveTitleText = Loc("RenderTarget.Export.Title", "Export Render Target");
constexpr TextLiteral PngFilterText = Loc("RenderTarget.Export.Png", "PNG Image");
constexpr TextLiteral ExrFilterText = Loc("RenderTarget.Export.Exr", "OpenEXR Image");

} // namespace

RenderTargetSaveDialog::RenderTargetSaveDialog(Allocator& allocator) noexcept
    : allocator_(allocator), title_(allocator), filterName_(allocator), fileName_(allocator),
      folder_(allocator), chosen_(allocator) {
}

void RenderTargetSaveDialog::Hold(RenderTargetRead&& image, Done&& done) noexcept {
    image_ = Move(image);
    done_ = Move(done);
}

Result<void> RenderTargetSaveDialog::Open(const ui::Element& from, StringView name,
                                          RenderTargetRead&& image, Done&& done) noexcept {
    if (isPending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ui::UiHostServices* host = from.FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    const StringView extension = RenderTargetFileExtension(image.format);
    if (service == nullptr || extension.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 풀지 못한 글은 원문이 담긴다. 그대로 연다.
    (void)from.ResolveDisplayText(Text(SaveTitleText), title_);
    (void)from.ResolveDisplayText(Text(extension == "png" ? PngFilterText : ExrFilterText),
                                  filterName_);
    if (filterName_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto fileName = TryFormat(allocator_, "{}.{}", name, extension);
    if (!fileName) {
        return Result<void>::Failure(fileName.Error());
    }

    fileName_ = Move(fileName.Value());
    chosen_.Clear();
    error_ = ErrorCode::None;
    const SharedPtr<RenderTargetSaveDialog> self = SharedFromThis();
    auto posted =
        service->Post(ui::SystemModalTask::CreateWeak(self, &RenderTargetSaveDialog::Run),
                      ui::SystemModalDone::CreateWeak(self, &RenderTargetSaveDialog::Deliver));
    if (posted) {
        Hold(Move(image), Move(done));
        isPending_ = true;
    }

    return posted;
}

void RenderTargetSaveDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    const StringView extensions[] = {RenderTargetFileExtension(image_.format)};
    const desktop_dialogs::FileDialogFilter filters[] = {{filterName_.View(), extensions}};
    desktop_dialogs::SaveFileDialogArgs args;
    args.parent = {owner.window, owner.instance};
    args.title = title_.View();
    args.initialDirectory = folder_.View();
    args.defaultFileName = fileName_.View();
    args.filters = filters;
    if (auto shown = desktop_dialogs::ShowSaveFileDialog(allocator_, args, chosen_); !shown) {
        error_ = shown.Error();
    }
}

void RenderTargetSaveDialog::Deliver() noexcept {
    isPending_ = false;
    if (error_ != ErrorCode::None) {
        const Done done = Move(done_);
        image_ = {};
        done.ExecuteIfBound({}, error_);
        return;
    }

    if (chosen_.IsEmpty()) {
        done_ = {};
        image_ = {};
        return;
    }

    const String path = Move(chosen_);
    chosen_.Clear();
    SaveTo(path.View());
}

void RenderTargetSaveDialog::SaveTo(StringView path) noexcept {
    const auto written = Write(path);
    // done이 다음 저장을 시작할 수 있다.
    const Done done = Move(done_);
    image_ = {};
    done.ExecuteIfBound(path, written ? ErrorCode::None : written.Error());
}

Result<void> RenderTargetSaveDialog::Write(StringView path) noexcept {
    // Directory는 드라이브의 루트를 잃는다("C:/x.png"가 "C:"가 된다).
    const auto folder = Path::Parent(path);
    const auto name = Path::FileName(path);
    if (!folder || !name || name.Value().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> bytes(allocator_);
    if (auto encoded = EncodeRenderTargetFile(allocator_, image_, bytes); !encoded) {
        return encoded;
    }

    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator_, folder.Value(),
                                       name.Value(), bytes.View());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorTexture, "'{File}' may be lost if the system stops now", path);
    }

    // 기억하지 못하면 다음 창이 OS가 정한 폴더에서 열린다.
    (void)folder_.TryAssign(folder.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
