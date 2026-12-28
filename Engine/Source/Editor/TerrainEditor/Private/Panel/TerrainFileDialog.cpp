// 높이나 칠 layer의 파일을 고르는 창(Docs/Design/Terrain 7.9.6절, 8.9.8절, 8.10.6절).
#include "TerrainFileDialog.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/Path.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainFileTiles.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Element.h>
#include <UiCore/UiHostServices.h>

namespace rocks {

namespace {

constexpr TextLiteral FileDialogTitle = Loc("TerrainEditor.FileDialog.Title", "Import Heightmap");
constexpr TextLiteral FileDialogSaveTitle =
    Loc("TerrainEditor.FileDialog.Save.Title", "Export Heightmap");
constexpr TextLiteral FileDialogLayerTitle =
    Loc("TerrainEditor.FileDialog.Layer.Title", "Import Layer");
constexpr TextLiteral FileDialogSaveLayerTitle =
    Loc("TerrainEditor.FileDialog.SaveLayer.Title", "Export Layer");
constexpr TextLiteral FileDialogSaveNamedLayerTitle =
    Loc("TerrainEditor.FileDialog.SaveNamedLayer.Title", "Export Layer {Name}");
constexpr TextLiteral FileDialogTiledTitle = Loc("TerrainEditor.FileDialog.Tiled.Title", "Terrain");
constexpr TextLiteral FileDialogTiledMessage =
    Loc("TerrainEditor.FileDialog.Tiled.Message", "Use ''{Name}'' Tiled Image?");

} // namespace

TerrainFileDialog::TerrainFileDialog(Allocator& allocator, const ui::Element& from,
                                     SharedPtr<ui::TextShaper> shaper,
                                     const TerrainFileFormatRegistry& formats,
                                     TerrainFileDialogKind kind) noexcept
    : allocator_(allocator), from_(from), shaper_(Move(shaper)), formats_(formats), kind_(kind) {
}

Result<void> TerrainFileDialog::Open(StringView folder) noexcept {
    return Post(folder, {}, {}, false);
}

Result<void> TerrainFileDialog::Save(StringView folder, StringView file,
                                     StringView layer) noexcept {
    const auto name = Path::FileName(file);
    return Post(folder, name ? name.Value() : StringView(), layer, true);
}

Text TerrainFileDialog::Title() const noexcept {
    const bool isLayer = kind_ == TerrainFileDialogKind::Layer;
    if (!isSaving_) {
        return Text(isLayer ? FileDialogLayerTitle : FileDialogTitle);
    }

    if (!isLayer || layer_.IsEmpty()) {
        return Text(isLayer ? FileDialogSaveLayerTitle : FileDialogSaveTitle);
    }

    return FileDialogSaveNamedLayerTitle.Format({{"Name", Text::FromValue(layer_.View())}});
}

Result<void> TerrainFileDialog::Post(StringView folder, StringView fileName, StringView layer,
                                     bool saves) noexcept {
    const auto fail = [](ErrorCode error) noexcept {
        Log::Warning(LogTerrainEditor, "The terrain file dialog could not open: {Error}",
                     ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    if (isPending_) {
        return fail(ErrorCode::Busy);
    }

    const ui::UiHostServices* host = from_.FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    if (service == nullptr) {
        return fail(ErrorCode::Unsupported);
    }

    if (auto copied = folder_.TryAssign(folder); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = fileName_.TryAssign(fileName); !copied) {
        return fail(copied.Error());
    }

    if (auto copied = layer_.TryAssign(layer); !copied) {
        return fail(copied.Error());
    }

    // 고른 파일은 모달 범위를 닫은 뒤 넘긴다. 물음 창이 그 밖에서 열린다.
    const SharedPtr<TerrainFileDialog> self = SharedFromThis();
    auto posted = service->Post(ui::SystemModalTask::CreateWeak(self, &TerrainFileDialog::Run),
                                ui::SystemModalDone::CreateWeak(self, &TerrainFileDialog::Deliver));
    if (!posted) {
        return fail(posted.Error());
    }

    isPending_ = true;
    isSaving_ = saves;
    return posted;
}

Result<void> TerrainFileDialog::Resolve(const Text& text, String& out) const noexcept {
    // 풀지 못하면 Error 로그를 남기고 원문을 담는다. 그대로 연다.
    auto shown = from_.ResolveDisplayText(text, out);
    return shown || (shown.Error() != ErrorCode::OutOfMemory &&
                     shown.Error() != ErrorCode::InvalidArgument)
               ? Result<void>::Success()
               : Move(shown);
}

Result<void> TerrainFileDialog::BuildFilters() noexcept {
    filters_.Clear();
    names_.Clear();
    return kind_ == TerrainFileDialogKind::Layer ? AddFilters(formats_.WeightFormats())
                                                 : AddFilters(formats_.HeightFormats());
}

template <class FormatRef>
Result<void> TerrainFileDialog::AddFilters(Span<const FormatRef> formats) noexcept {
    // 이름 배열이 자리를 옮기지 않게 먼저 잡는다.
    auto built = names_.TryReserve(formats.Size());
    for (usize index = 0; built && index < formats.Size(); ++index) {
        if (isSaving_ && !formats[index]->CanWrite()) {
            continue;
        }

        String name(allocator_);
        built = Resolve(formats[index]->Description(), name);
        if (built) {
            built = names_.TryPushBack(Move(name));
        }

        if (built) {
            built = filters_.TryPushBack(
                {names_[names_.Size() - 1].View(), formats[index]->Extensions()});
        }
    }

    return built;
}

Result<bool> TerrainFileDialog::ShowDialog(const ui::SystemModalOwner& owner) noexcept {
    String title(allocator_);
    auto ready = BuildFilters();
    if (ready) {
        ready = Resolve(Title(), title);
    }

    if (!ready) {
        return Result<bool>::Failure(ready.Error());
    }

    const platform::NativeWindowHandle parent{owner.window, owner.instance};
    if (isSaving_) {
        desktop_dialogs::SaveFileDialogArgs saving;
        saving.parent = parent;
        saving.title = title.View();
        saving.initialDirectory = folder_.View();
        saving.defaultFileName = fileName_.View();
        saving.filters = filters_.View();
        String chosen(allocator_);
        auto shown = desktop_dialogs::ShowSaveFileDialog(allocator_, saving, chosen);
        if (shown && shown.Value()) {
            if (auto kept = files_.TryPushBack(Move(chosen)); !kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }

        return shown;
    }

    desktop_dialogs::OpenFileDialogArgs args;
    args.parent = parent;
    args.title = title.View();
    args.initialDirectory = folder_.View();
    args.filters = filters_.View();
    return desktop_dialogs::ShowOpenFileDialog(allocator_, args, files_);
}

void TerrainFileDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    files_.Clear();
    if (const auto chosen = ShowDialog(owner); !chosen) {
        files_.Clear();
        Log::Warning(LogTerrainEditor, "The terrain file dialog failed: {Error}",
                     ErrorCodeName(chosen.Error()));
    }
}

void TerrainFileDialog::Deliver() noexcept {
    isPending_ = false;
    if (files_.IsEmpty()) {
        return;
    }

    const String file = Move(files_[0]);
    files_.Clear();
    if (isSaving_) {
        saved_.ExecuteIfBound(file.View());
    } else {
        TakeFile(file.View());
    }
}

void TerrainFileDialog::TakeFile(StringView path) noexcept {
    String pattern(allocator_);
    auto asked = TerrainFileTiles::MakePattern(platform::PhysicalFileSystem(), path, pattern);
    if (asked && !pattern.IsEmpty()) {
        asked = single_.TryAssign(path);
        if (asked) {
            asked = tiled_.TryAssign(pattern.View());
        }

        if (asked) {
            const auto name = Path::FileName(tiled_.View());
            asked = Ask(FileDialogTiledMessage.Format(
                {{"Name", Text::FromValue(name ? name.Value() : tiled_.View())}}));
        }

        if (asked) {
            return;
        }
    }

    if (!asked) {
        Log::Warning(LogTerrainEditor, "The tiles next to {File} could not be offered: {Error}",
                     path, ErrorCodeName(asked.Error()));
    }

    picked_.ExecuteIfBound(path);
}

Result<void> TerrainFileDialog::Ask(Text&& message) noexcept {
    auto answer = AnswerCallback::CreateWeak(SharedFromThis(), &TerrainFileDialog::Answer);
    if (ask_.IsBound()) {
        return ask_.Execute(Move(message), Move(answer));
    }

    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto shown = dialog ? dialog.Value()->Initialize({.category = ui::AppMessageCategory::Info,
                                                      .type = ui::AppMessageType::YesNo,
                                                      .message = Move(message),
                                                      .title = Text(FileDialogTiledTitle)})
                        : Result<void>::Failure(dialog.Error());
    return shown ? dialog.Value()->Show(from_, Move(answer)) : Move(shown);
}

void TerrainFileDialog::Answer(ui::AppReturnType answer) noexcept {
    // 부르는 동안 다음 물음이 두 답을 바꿀 수 있다.
    const String chosen = Move(answer == ui::AppReturnType::Yes ? tiled_ : single_);
    tiled_ = String(TerrainAllocator());
    single_ = String(TerrainAllocator());
    if (answer == ui::AppReturnType::Yes || answer == ui::AppReturnType::No) {
        picked_.ExecuteIfBound(chosen.View());
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
