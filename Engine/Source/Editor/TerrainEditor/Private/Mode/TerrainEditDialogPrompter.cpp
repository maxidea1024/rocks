// 도구를 쓰지 못한 까닭의 메시지 창(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEntry.h"
#include "../Layers/TerrainAutoFillOptions.h"
#include "../Panel/EditLayers/TerrainEditLayerPlaceDialog.h"
#include "../TerrainEditorLog.h"
#include "TerrainAutoFillDialog.h"
#include "TerrainEditDialogPrompter.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Clipboard.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks {

namespace {

constexpr TextLiteral EditBlockedTitle = Loc("TerrainEditor.Blocked.Title", "Terrain");
constexpr TextLiteral EditLayerKindTitle =
    Loc("TerrainEditor.EditLayers.PickKind", "Pick Terrain Edit Layer Class");
constexpr TextLiteral RemoveLayerTitle =
    Loc("TerrainEditor.Layers.Remove.Title", "Delete Target Layer");
constexpr TextLiteral RemoveLayerMessage =
    Loc("TerrainEditor.Layers.Remove.Message", "Are you sure you want to delete this layer?");
constexpr TextLiteral JoinSplinesMessage =
    Loc("TerrainEditor.Splines.JoinNeighbors",
        "Control point has two segments attached, do you want to join them?");

} // namespace

void TerrainEditDialogPrompter::ShowBlocked(const ui::Element& from,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            TerrainEditBlock block) noexcept {
    if (block != TerrainEditBlock::None) {
        ShowRefusal(from, shaper, TerrainEditBlockText(block));
    }
}

void TerrainEditDialogPrompter::ShowRefusal(const ui::Element& from,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            Text&& message) noexcept {
    const Result<void> shown = Ask(from, shaper, ui::AppMessageType::Ok, Move(message),
                                   Text(EditBlockedTitle), ui::AppReturnType::Ok, {});
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The reason a terrain edit was refused could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void TerrainEditDialogPrompter::AskEditLayerKind(const ui::Element& from,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 TypeRegistry& types,
                                                 Delegate<void(TypeId)>&& accept) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog =
        SharedPtr<editor::ClassPickerDialog>::TryMake(allocator_, allocator_, shaper, clipboard);
    const Result<void> shown =
        dialog ? dialog.Value()->Open(from, types,
                                      {.title = Text(EditLayerKindTitle),
                                       .base = ObjectTypeIdOf<TerrainEditLayer>()},
                                      Move(accept))
               : Result<void>::Failure(dialog.Error());
    if (!shown) {
        Log::Error(LogTerrainEditor,
                   "The dialog for the kind of a new edit layer could not be opened: {Error}",
                   ErrorCodeName(shown.Error()));
    }
}

bool TerrainEditDialogPrompter::AskEditLayerPlace(const ui::Element& from,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  Span<const TerrainEditLayerEntry> layers,
                                                  const Guid& layer,
                                                  Delegate<void(const Guid&)>&& placed) noexcept {
    auto dialog = SharedPtr<TerrainEditLayerPlaceDialog>::TryMake(allocator_, allocator_, shaper);
    const Result<void> shown = dialog ? dialog.Value()->Open(from, layers, layer, Move(placed))
                                      : Result<void>::Failure(dialog.Error());
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The dialog for the place of a new edit layer could not be opened; the layer "
                     "stays on top: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    return shown.IsOk();
}

void TerrainEditDialogPrompter::AskEditLayer(const ui::Element& from,
                                             const SharedPtr<ui::TextShaper>& shaper,
                                             Text&& message, Delegate<void()>&& accept) noexcept {
    const Result<void> shown = Ask(from, shaper, ui::AppMessageType::YesNo, Move(message),
                                   Text(EditBlockedTitle), ui::AppReturnType::Yes, Move(accept));
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about an edit layer could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void TerrainEditDialogPrompter::AskImportSize(const ui::Element& from,
                                              const SharedPtr<ui::TextShaper>& shaper,
                                              const TerrainFileSize& file,
                                              const TerrainFileSize& terrain,
                                              Delegate<void()>&& accept) noexcept {
    const Result<void> shown =
        Ask(from, shaper, ui::AppMessageType::OkCancel, TerrainImportSizeQuestion(file, terrain),
            Text(EditBlockedTitle), ui::AppReturnType::Ok, Move(accept));
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about the size of the heightmap could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void TerrainEditDialogPrompter::AskRemoveLayer(const ui::Element& from,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               Delegate<void()>&& accept) noexcept {
    const Result<void> shown =
        Ask(from, shaper, ui::AppMessageType::YesNo, Text(RemoveLayerMessage),
            Text(RemoveLayerTitle), ui::AppReturnType::Yes, Move(accept));
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about deleting a target layer could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> TerrainEditDialogPrompter::Ask(const ui::Element& from,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            ui::AppMessageType type, Text&& message, Text&& title,
                                            ui::AppReturnType answer,
                                            Delegate<void()>&& accept) noexcept {
    // 창은 이 객체보다 오래 남을 수 있다.
    auto kept = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(accept));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    const auto answered = [call = Move(kept.Value()), answer](ui::AppReturnType pressed) noexcept {
        if (pressed == answer) {
            call->ExecuteIfBound();
        }
    };
    return Open(from, shaper, type, Move(message), Move(title),
                ui::MessageDialog::ResultCallback::CreateLambda(answered));
}

Result<void> TerrainEditDialogPrompter::Open(const ui::Element& from,
                                             const SharedPtr<ui::TextShaper>& shaper,
                                             ui::AppMessageType type, Text&& message, Text&& title,
                                             Delegate<void(ui::AppReturnType)>&& closed) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper, clipboard);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto made =
        dialog.Value()->Initialize({.type = type, .message = Move(message), .title = Move(title)});
    return made ? dialog.Value()->Show(from, Move(closed)) : Move(made);
}

bool TerrainEditDialogPrompter::AskJoinSplineNeighbors(
    const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
    Delegate<void(TerrainSplineJoinAnswer)>&& answered) noexcept {
    using Answer = TerrainSplineJoinAnswer;
    auto kept = SharedPtr<Delegate<void(Answer)>>::TryMake(allocator_, Move(answered));
    Result<void> shown = kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
    if (kept) {
        const auto closed = [call = Move(kept.Value())](ui::AppReturnType pressed) noexcept {
            call->ExecuteIfBound(pressed == ui::AppReturnType::Yes  ? Answer::Join
                                 : pressed == ui::AppReturnType::No ? Answer::Delete
                                                                    : Answer::Keep);
        };
        shown =
            Open(from, shaper, ui::AppMessageType::YesNoCancel, Text(JoinSplinesMessage),
                 Text(EditBlockedTitle), ui::MessageDialog::ResultCallback::CreateLambda(closed));
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about joining terrain splines could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    return shown.IsOk();
}

void TerrainEditDialogPrompter::AskAutoFill(
    const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper, StringView folder,
    Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept {
    OpenAutoFill(from, shaper, folder, false, Move(accept));
}

void TerrainEditDialogPrompter::AskFillNewLayers(
    const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper, StringView folder,
    Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept {
    OpenAutoFill(from, shaper, folder, true, Move(accept));
}

void TerrainEditDialogPrompter::OpenAutoFill(
    const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper, StringView folder,
    bool isNewTerrain, Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept {
    auto dialog = SharedPtr<TerrainAutoFillDialog>::TryMake(allocator_, allocator_, shaper);
    Result<void> shown = dialog ? dialog.Value()->Open(from, folder, isNewTerrain, Move(accept))
                                : Result<void>::Failure(dialog.Error());
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about filling the layer info assets could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
