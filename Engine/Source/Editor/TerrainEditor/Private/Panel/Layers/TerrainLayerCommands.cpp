// Target Layers 묶음의 화면이 부르는 명령(Docs/Design/Terrain 8.10.5절): 고르기, 묻는 창, 이름
// 고치기의 예약, layer info의 만들기와 열기, Layer Debug의 색.
#include "TerrainLayerCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainAutoFillOptions.h"
#include "../../Layers/TerrainLayerEntry.h"
#include "../../Layers/TerrainLayerInfoAssets.h"
#include "../../Layers/TerrainLayerInfoNames.h"
#include "../../Layers/TerrainLayerList.h"
#include "../../Layers/TerrainPaintLayerEditing.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditPrompter.h"
#include "../../TerrainEditorLog.h"
#include "../../Tools/TerrainToolKind.h"
#include "../../Tools/TerrainToolPreferences.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Localization/Loc.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <UiFramework/Application/Application.h>

namespace rocks {

namespace {

constexpr TextLiteral LayerCreateInfoTitle =
    Loc("TerrainEditor.Layers.CreateInfo.Title", "Create New Terrain Layer Info");

// 경로 창의 처음 이름을 짓는 자리다. 이름 하나의 상한보다 넉넉하다.
constexpr usize LayerInfoNameCapacity = 128;

} // namespace

const TerrainLayerEntry* TerrainLayerCommands::Find(Name layer) const noexcept {
    return mode_ != nullptr ? mode_->LayerList().Find(layer) : nullptr;
}

TerrainWorldDisplay* TerrainLayerCommands::Display() const noexcept {
    return mode_ != nullptr ? mode_->Display() : nullptr;
}

bool TerrainLayerCommands::ShowsPreviews() const noexcept {
    return mode_ != nullptr && ui_.assets.thumbnails != nullptr && mode_->ShowsLayerPreviews();
}

bool TerrainLayerCommands::NotePreviewResult(Name layer, ErrorCode error) noexcept {
    for (usize index = 0; index < previewErrors_.Size(); ++index) {
        PreviewError& known = previewErrors_[index];
        if (known.layer != layer) {
            continue;
        }

        const bool isNew = error != ErrorCode::None && error != known.error;
        known.error = error;
        return isNew;
    }

    if (error == ErrorCode::None) {
        return false;
    }

    // 적지 못하면 다음에 다시 알린다.
    (void)previewErrors_.TryPushBack({.layer = layer, .error = error});
    return true;
}

Result<SharedPtr<DerivedAssetUse>>
TerrainLayerCommands::AcquirePreview(const TerrainLayerEntry& entry) noexcept {
    DerivedAssetRecipes* recipes =
        ShowsPreviews() && !entry.material.IsNull() ? mode_->DerivedRecipes() : nullptr;
    return recipes != nullptr ? previews_.Acquire(*recipes, entry.material, entry.name.View())
                              : Result<SharedPtr<DerivedAssetUse>>::Success({});
}

// --- 고르기와 지금 상태

bool TerrainLayerCommands::IsSelected(Name layer) const noexcept {
    return mode_ != nullptr && !layer.IsNone() && mode_->PaintLayer() == layer;
}

void TerrainLayerCommands::Select(Name layer) noexcept {
    if (Find(layer) != nullptr) {
        mode_->SetPaintLayer(layer);
    }
}

TerrainLayerAction TerrainLayerCommands::Action(Name layer,
                                                const ui::Element& from) const noexcept {
    if (mode_ == nullptr) {
        return TerrainLayerAction::None;
    }

    editor::EditorViewportModifiers held;
    if (const ui::Application* app = ui::Application::Find(from)) {
        const uint32 user = app->LastInputUser();
        held = {.control = app->IsControlDown(user),
                .shift = app->IsShiftDown(user),
                .alt = app->IsAltDown(user),
                .super = app->IsSuperDown(user)};
    }

    return mode_->LayerAction(layer, held);
}

bool TerrainLayerCommands::ShowsUsage() const noexcept {
    const TerrainWorldDisplay* display = Display();
    return display != nullptr && display->ViewMode() == TerrainViewMode::LayerUsage;
}

bool TerrainLayerCommands::ShowsDebug() const noexcept {
    const TerrainWorldDisplay* display = Display();
    return display != nullptr && display->ViewMode() == TerrainViewMode::LayerDebug;
}

uint8 TerrainLayerCommands::DebugChannel(Name layer) const noexcept {
    const TerrainWorldDisplay* display = Display();
    if (display == nullptr) {
        return 0;
    }

    for (const TerrainWorldDisplay::LayerChannels& shown : display->CurrentInputs().debugChannels) {
        if (shown.terrain == mode_->TerrainGuid() && shown.layerName == layer) {
            return shown.channels;
        }
    }

    return 0;
}

void TerrainLayerCommands::SetDebugChannel(Name layer, uint8 channel) noexcept {
    if (mode_ != nullptr) {
        mode_->SetLayerDebugChannel(layer, channel);
    }
}

// --- 목록

void TerrainLayerCommands::AddLayer() noexcept {
    if (mode_ != nullptr && mode_->PaintLayers().Add()) {
        RequestRename(mode_->PaintLayer());
    }
}

void TerrainLayerCommands::AutoFill(const TerrainAutoFillOptions& options) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->PaintLayers().AutoFill(options);
    }
}

void TerrainLayerCommands::AskAutoFill(const ui::Element& from) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    String folder(TerrainAllocator());
    if (auto read = mode_->PaintLayers().ReadFolder(folder); !read) {
        Log::Error(LogTerrainEditor, "The folder of the terrain layer infos is not known: {Error}",
                   ErrorCodeName(read.Error()));
        return;
    }

    mode_->Prompter().AskAutoFill(from, ui_.shaper, folder.View(),
                                  Delegate<void(const TerrainAutoFillOptions&)>::CreateWeak(
                                      SharedFromThis(), &TerrainLayerCommands::AutoFill));
}

void TerrainLayerCommands::AskRemove(Name layer, const ui::Element& from) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    const WeakPtr<TerrainLayerCommands> weak = WeakFromThis();
    mode_->Prompter().AskRemoveLayer(from, ui_.shaper,
                                     Delegate<void()>::CreateLambda([weak, layer]() noexcept {
                                         const SharedPtr<TerrainLayerCommands> self = weak.Lock();
                                         if (self && self->mode_ != nullptr) {
                                             (void)self->mode_->PaintLayers().Remove(layer);
                                         }
                                     }));
}

bool TerrainLayerCommands::GoesBelow(Name layer, Name target) const noexcept {
    if (mode_ == nullptr) {
        return false;
    }

    for (const Name shown : mode_->LayerList().Order()) {
        if (shown == layer || shown == target) {
            return shown == layer;
        }
    }

    return false;
}

void TerrainLayerCommands::Reorder(Name layer, Name target) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->PaintLayers().MoveLayer(layer, target, mode_->LayerList().Order());
    }
}

void TerrainLayerCommands::SetSubtractive(Name layer, bool isSubtractive) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->PaintLayers().SetSubtractive(layer, isSubtractive);
    }
}

// --- 이름

bool TerrainLayerCommands::CheckName(Name layer, StringView text, Text& problem) const noexcept {
    if (mode_ == nullptr) {
        return true;
    }

    problem = mode_->PaintLayers().NameProblem(text, layer);
    return problem.IsEmpty();
}

void TerrainLayerCommands::Rename(Name layer, StringView text) noexcept {
    const TerrainLayerEntry* entry = Find(layer);
    if (entry != nullptr && !(entry->name.View() == text)) {
        (void)mode_->PaintLayers().Rename(layer, text);
    }
}

// --- layer info

bool TerrainLayerCommands::CanAssign(Name layer, const AssetId& asset) const noexcept {
    const TerrainLayerEntry* entry = Find(layer);
    if (entry == nullptr || ui_.assets.assets == nullptr) {
        return false;
    }

    const TerrainLayerInfoAssets assets(*ui_.assets.assets, mode_->Preferences().ProjectSettings());
    auto isNamed = assets.IsNamed(asset, entry->name.View());
    return isNamed && isNamed.Value();
}

void TerrainLayerCommands::Assign(Name layer, const AssetId& asset) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->PaintLayers().Assign(layer, asset);
    }
}

void TerrainLayerCommands::AskCreateInfo(Name layer, const ui::Element& from) noexcept {
    const TerrainLayerEntry* entry = Find(layer);
    if (entry == nullptr) {
        return;
    }

    const auto create = [weak = WeakPtr<TerrainLayerCommands>(WeakFromThis()),
                         layer](StringView path) noexcept {
        const SharedPtr<TerrainLayerCommands> self = weak.Lock();
        if (self && self->mode_ != nullptr) {
            self->ShowInfo(self->mode_->PaintLayers().CreateLayerInfoAt(layer, path));
        }
    };
    AskInfoPath(entry->name.View(), from, editor::PathDialogCallback::CreateLambda(create));
}

void TerrainLayerCommands::AskInfoPath(StringView layerName, const ui::Element& from,
                                       editor::PathDialogCallback&& accept) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    String folder(TerrainAllocator());
    StringBuilder<LayerInfoNameCapacity> name(TerrainAllocator());
    auto opened = mode_->PaintLayers().ReadFolder(folder);
    if (opened) {
        opened = TerrainLayerInfoNames::AppendName(layerName, 0, name);
    }

    if (opened) {
        const editor::ShellPathDialogArgs args{.title = Text(LayerCreateInfoTitle),
                                               .mode = editor::PathPickerMode::AssetName,
                                               .defaultFolder = folder.View(),
                                               .defaultName = name.View()};
        opened = ui_.assets.browsing != nullptr
                     ? ui_.assets.browsing->OpenPathDialog(from, args, Move(accept))
                     : Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!opened) {
        Log::Error(LogTerrainEditor,
                   "The dialog for a new terrain layer info could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }
}

void TerrainLayerCommands::ShowInfo(const AssetId& layerInfo) noexcept {
    if (layerInfo.IsNull() || ui_.assets.browsing == nullptr) {
        return;
    }

    if (auto shown = ui_.assets.browsing->ShowAsset(layerInfo); !shown) {
        Log::Warning(LogTerrainEditor,
                     "The new terrain layer info could not be shown in the Asset Browser: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void TerrainLayerCommands::OpenInfo(const AssetId& layerInfo) noexcept {
    if (layerInfo.IsNull() || ui_.assets.assets == nullptr || ui_.assets.kinds == nullptr) {
        return;
    }

    auto entry = ui_.assets.assets->Service().Index().FindById(layerInfo);
    auto opened = entry ? ui_.assets.kinds->Open(entry.Value()->type, layerInfo)
                        : Result<void>::Failure(entry.Error());
    if (!opened) {
        Log::Warning(LogTerrainEditor, "The terrain layer info could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

// --- 메뉴

void TerrainLayerCommands::OpenTransfer() noexcept {
    if (mode_ != nullptr) {
        (void)mode_->SetTool(TerrainToolKind::ImportExport);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
