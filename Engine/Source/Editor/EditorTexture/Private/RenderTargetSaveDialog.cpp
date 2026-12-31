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
#include <Localization/Loc.h>
#include <Platform/File.h>

// Docs/Design/RenderTargetTexture 8.2절.
namespace rocks::editor {

namespace {

constexpr TextLiteral SaveTitleText = Loc("RenderTarget.Export.Title", "Export Render Target");
constexpr TextLiteral PngFilterText = Loc("RenderTarget.Export.Png", "PNG Image");
constexpr TextLiteral ExrFilterText = Loc("RenderTarget.Export.Exr", "OpenEXR Image");

} // namespace

RenderTargetSaveDialog::RenderTargetSaveDialog(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

void RenderTargetSaveDialog::Hold(RenderTargetRead&& image, Done&& done) noexcept {
    image_ = Move(image);
    done_ = Move(done);
}

Result<void> RenderTargetSaveDialog::Open(const ui::Element& from, StringView name,
                                          RenderTargetRead&& image, Done&& done) noexcept {
    if (IsPending()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const StringView extension = RenderTargetFileExtension(image.format);
    if (extension.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!dialog_) {
        auto made = SharedPtr<ExportFileDialog>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        dialog_ = Move(made.Value());
    }

    auto fileName = TryFormat(allocator_, "{}.{}", name, extension);
    if (!fileName) {
        return Result<void>::Failure(fileName.Error());
    }

    auto opened = ExportFileDialog::Open(
        dialog_, from,
        {.title = Text(SaveTitleText),
         .fileName = fileName.Value().View(),
         .filterName = Text(extension == "png" ? PngFilterText : ExrFilterText),
         .extension = extension},
        ExportFileDialog::PickedCallback::CreateWeak(SharedFromThis(),
                                                     &RenderTargetSaveDialog::Finish));
    if (opened) {
        Hold(Move(image), Move(done));
    }

    return opened;
}

void RenderTargetSaveDialog::Finish(const Result<bool>& chosen, StringView file) noexcept {
    if (chosen && chosen.Value()) {
        SaveTo(file);
        return;
    }

    const Done done = Move(done_);
    image_ = {};
    if (!chosen) {
        done.ExecuteIfBound({}, chosen.Error());
    }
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

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
