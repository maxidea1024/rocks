// 지형 패널의 Edit Layers 묶음이 부르는 명령(Docs/Design/Terrain 8.11.3절): 묻는 창, 종류 고르기,
// 알파 끌기, Inspector.
#include "TerrainEditLayerCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEditing.h"
#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../../EditLayers/TerrainEditLayerList.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditPrompter.h"
#include "../../ScriptBrush/TerrainScriptBrushEditing.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeRegistry.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <UiCore/Element.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

namespace {

constexpr TextLiteral AskDeleteText =
    Loc("TerrainEditor.EditLayers.AskDelete", "The layer {Layer} will be deleted. Continue?");
constexpr TextLiteral AskCollapseText =
    Loc("TerrainEditor.EditLayers.AskCollapse",
        "The layer ''{Layer}'' will be collapsed into layer ''{Base}''. Continue?");
constexpr TextLiteral AskCollapseAllText = Loc(
    "TerrainEditor.EditLayers.AskCollapseAll",
    "All edit layer data will be collapsed into layer ''{Base}''. Script brushes and hidden edit "
    "layer data will be removed. Continue?");
constexpr TextLiteral AskClearText =
    Loc("TerrainEditor.EditLayers.AskClear",
        "Edit layer {Layer}'s {Target} data will be completely cleared. Continue?");
constexpr TextLiteral ClearHeightmapText =
    Loc("TerrainEditor.EditLayers.Target.Heightmap", "Heightmap");
constexpr TextLiteral ClearWeightmapText =
    Loc("TerrainEditor.EditLayers.Target.Weightmap", "Weightmap");
constexpr TextLiteral ClearVisibilityText =
    Loc("TerrainEditor.EditLayers.Target.Visibility", "Visibility");

Text ClearTargetText(TerrainToolTargetType type) noexcept {
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return Text(ClearHeightmapText);
    case TerrainToolTargetType::Weightmap:
        return Text(ClearWeightmapText);
    case TerrainToolTargetType::Visibility:
        break;
    }

    return Text(ClearVisibilityText);
}

Text LayerNameText(const TerrainEditLayerEntry& entry) noexcept {
    return Text::FromValue(entry.nameText.View());
}

// 묻는 동안 모드가 끝났을 수 있다. 할 수 있는지는 명령이 다시 본다.
template <typename Command>
Delegate<void()> WhenAccepted(const WeakPtr<TerrainEditLayerCommands>& commands, const Guid& layer,
                              const Command&) noexcept {
    return Delegate<void()>::CreateLambda([commands, layer]() noexcept {
        const SharedPtr<TerrainEditLayerCommands> self = commands.Lock();
        if (self && self->Mode() != nullptr) {
            Command{}(self->Mode()->EditLayers(), layer);
        }
    });
}

} // namespace

void TerrainEditLayerCommands::Detach() noexcept {
    EndAlpha();
    mode_ = nullptr;
    renaming_ = {};
}

const TerrainEditLayerEntry* TerrainEditLayerCommands::Find(const Guid& layer) const noexcept {
    return mode_ != nullptr ? mode_->EditLayerList().Find(layer) : nullptr;
}

TerrainEditLayerCheck TerrainEditLayerCommands::Check(TerrainEditLayerAction action,
                                                      const Guid& layer) const noexcept {
    return mode_ != nullptr ? mode_->EditLayers().Check(action, layer)
                            : TerrainEditLayerCheck{.isAllowed = false, .toolTip = {}};
}

Result<void> TerrainEditLayerCommands::SyncAction(ui::Element& cell, Text& shown,
                                                  TerrainEditLayerAction action,
                                                  const Guid& layer) noexcept {
    TerrainEditLayerCheck check = Check(action, layer);
    cell.SetEnabled(check.isAllowed);
    return SyncToolTip(cell, shown, Move(check.toolTip));
}

Result<void> TerrainEditLayerCommands::SyncToolTip(ui::Element& cell, Text& shown,
                                                   Text&& toolTip) noexcept {
    if (shown.IsIdentical(toolTip)) {
        return Result<void>::Success();
    }

    auto set = ui::SetTextToolTip(cell, allocator_, ui_.shaper, toolTip);
    if (set) {
        shown = Move(toolTip);
    }

    return set;
}

ui::VectorImageKey TerrainEditLayerCommands::KindIcon(TypeId kind) noexcept {
    return icons_.Find(mode_ != nullptr ? &mode_->Types() : nullptr, kind);
}

Text TerrainEditLayerCommands::KindHelp(TypeId kind) const noexcept {
    if (mode_ == nullptr) {
        return {};
    }

    auto lease = mode_->Types().Acquire(kind);
    auto help = lease ? TypeHelp(lease.Value().Schema()) : Result<Text>::Failure(lease.Error());
    return help ? Move(help.Value()) : Text();
}

bool TerrainEditLayerCommands::IsSelected(const Guid& layer) const noexcept {
    return mode_ != nullptr && mode_->EditLayer() == layer;
}

void TerrainEditLayerCommands::Select(const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        mode_->SetEditLayer(layer);
    }
}

void TerrainEditLayerCommands::ToggleSplinesTool(const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        mode_->ToggleSplinesTool(layer);
    }
}

void TerrainEditLayerCommands::ToggleVisible(const Guid& layer) noexcept {
    if (const TerrainEditLayerEntry* entry = Find(layer)) {
        (void)mode_->EditLayers().SetVisible(layer, !entry->isVisible);
    }
}

void TerrainEditLayerCommands::ToggleLocked(const Guid& layer) noexcept {
    if (const TerrainEditLayerEntry* entry = Find(layer)) {
        (void)mode_->EditLayers().SetLocked(layer, !entry->isLocked);
        // 잠겨서 하지 못했다는 알림이 푼 뒤에 남지 않게 한다.
        mode_->ScriptBrushes().ForgetNotice();
    }
}

void TerrainEditLayerCommands::ShowOnly(const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->EditLayers().ShowOnly(layer);
    }
}

void TerrainEditLayerCommands::ShowAll() noexcept {
    if (mode_ != nullptr) {
        (void)mode_->EditLayers().ShowAll();
    }
}

void TerrainEditLayerCommands::Inspect(const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        mode_->InspectEditLayer(layer);
    }
}

// --- 묻고 하는 명령

void TerrainEditLayerCommands::AskCreate(const WeakPtr<ui::Element>& from) noexcept {
    const SharedPtr<ui::Element> opener = from.Lock();
    if (mode_ == nullptr || !opener) {
        return;
    }

    const auto create = [commands = WeakPtr<TerrainEditLayerCommands>(WeakFromThis()),
                         from](TypeId kind) noexcept {
        const SharedPtr<TerrainEditLayerCommands> self = commands.Lock();
        if (!self || self->mode_ == nullptr) {
            return;
        }

        TerrainEditLayerEditing& layers = self->mode_->EditLayers();
        const Guid made = layers.Create(kind);
        const SharedPtr<ui::Element> shown = from.Lock();
        if (!(made == Guid{}) || !shown || !layers.Notice()) {
            return;
        }

        Text message = layers.Notice()->message.Clone();
        layers.ForgetNotice();
        self->mode_->Prompter().ShowRefusal(*shown, self->ui_.shaper, Move(message));
    };
    mode_->Prompter().AskEditLayerKind(*opener, ui_.shaper, mode_->Types(),
                                       Delegate<void(TypeId)>::CreateLambda(create));
}

void TerrainEditLayerCommands::AskDelete(const Guid& layer, const ui::Element& from) noexcept {
    const TerrainEditLayerEntry* entry = Find(layer);
    if (entry == nullptr) {
        return;
    }

    const auto erase = [](TerrainEditLayerEditing& layers, const Guid& erased) noexcept {
        (void)layers.Delete(erased);
    };
    mode_->Prompter().AskEditLayer(from, ui_.shaper,
                                   AskDeleteText.Format({{"Layer", LayerNameText(*entry)}}),
                                   WhenAccepted(WeakFromThis(), layer, erase));
}

void TerrainEditLayerCommands::AskCollapse(const Guid& layer, const ui::Element& from) noexcept {
    const TerrainEditLayerEntry* entry = Find(layer);
    const TerrainEditLayerEntry* base =
        entry != nullptr ? mode_->EditLayerList().Below(layer) : nullptr;
    if (base == nullptr) {
        return;
    }

    const auto collapse = [](TerrainEditLayerEditing& layers, const Guid& top) noexcept {
        (void)layers.Collapse(top);
    };
    mode_->Prompter().AskEditLayer(
        from, ui_.shaper,
        AskCollapseText.Format({{"Layer", LayerNameText(*entry)}, {"Base", LayerNameText(*base)}}),
        WhenAccepted(WeakFromThis(), layer, collapse));
}

void TerrainEditLayerCommands::AskCollapseAll(const ui::Element& from) noexcept {
    const TerrainEditLayerEntry* base =
        mode_ != nullptr ? mode_->EditLayerList().Bottom() : nullptr;
    if (base == nullptr) {
        return;
    }

    const auto collapse = [](TerrainEditLayerEditing& layers, const Guid&) noexcept {
        (void)layers.CollapseAll();
    };
    mode_->Prompter().AskEditLayer(from, ui_.shaper,
                                   AskCollapseAllText.Format({{"Base", LayerNameText(*base)}}),
                                   WhenAccepted(WeakFromThis(), Guid{}, collapse));
}

void TerrainEditLayerCommands::AskClear(const Guid& layer, const ui::Element& from) noexcept {
    const TerrainEditLayerEntry* entry = Find(layer);
    if (entry == nullptr) {
        return;
    }

    const auto clear = [](TerrainEditLayerEditing& layers, const Guid& cleared) noexcept {
        (void)layers.Clear(cleared);
    };
    mode_->Prompter().AskEditLayer(
        from, ui_.shaper,
        AskClearText.Format({{"Layer", LayerNameText(*entry)},
                             {"Target", ClearTargetText(mode_->LayerTargetType())}}),
        WhenAccepted(WeakFromThis(), layer, clear));
}

// --- 차례

bool TerrainEditLayerCommands::CanMove(const Guid& layer) const noexcept {
    return mode_ != nullptr && mode_->AffectsEditLayers() &&
           Check(TerrainEditLayerAction::Reorder, layer).isAllowed;
}

bool TerrainEditLayerCommands::GoesBelow(const Guid& layer, const Guid& target) const noexcept {
    if (mode_ == nullptr) {
        return false;
    }

    // 옮기는 줄이 target보다 먼저 보이면 아래로 간다. 목록은 위 layer부터다.
    for (const TerrainEditLayerEntry& entry : mode_->EditLayerList().Entries()) {
        if (entry.layer == layer || entry.layer == target) {
            return entry.layer == layer;
        }
    }

    return false;
}

void TerrainEditLayerCommands::MoveTo(const Guid& layer, const Guid& target) noexcept {
    if (mode_ != nullptr && !(layer == target)) {
        (void)mode_->EditLayers().MoveTo(layer, target);
    }
}

// --- 스크립트 brush

bool TerrainEditLayerCommands::CanTakeBrush(const Guid& terrainGuid, const Guid& from,
                                            const Guid& layer) const noexcept {
    const TerrainEditLayerEntry* const entry = Find(layer);
    return mode_ != nullptr && entry != nullptr && terrainGuid == mode_->TerrainGuid() &&
           mode_->CanEditLevel() && !(from == layer) && entry->acceptsBrushes && !entry->isLocked;
}

void TerrainEditLayerCommands::TakeBrush(ObjectHandle brush, const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().MoveToLayer(brush, layer);
    }
}

void TerrainEditLayerCommands::AssignBrush(ObjectHandle brush, const Guid& layer) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().Assign(brush, layer);
    }
}

// --- 이름

bool TerrainEditLayerCommands::CheckName(const Guid& layer, StringView text,
                                         Text& problem) const noexcept {
    if (mode_ != nullptr) {
        problem = mode_->EditLayers().NameProblem(text, layer);
    }

    return problem.IsEmpty();
}

void TerrainEditLayerCommands::Rename(const Guid& layer, StringView text) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->EditLayers().Rename(layer, text);
    }
}

// --- 알파

void TerrainEditLayerCommands::BeginAlpha(const Guid& layer,
                                          const WeakPtr<ui::Element>& cell) noexcept {
    EndAlpha();
    if (mode_ == nullptr) {
        return;
    }

    isDraggingAlpha_ = true;
    alphaCell_ = cell;
    (void)mode_->EditLayers().BeginAlpha(layer);
}

void TerrainEditLayerCommands::DragAlpha(double alpha) noexcept {
    if (mode_ != nullptr && isDraggingAlpha_) {
        mode_->EditLayers().DragAlpha(static_cast<float>(alpha));
    }
}

void TerrainEditLayerCommands::CommitAlpha(const Guid& layer, double alpha) noexcept {
    if (isDraggingAlpha_) {
        DragAlpha(alpha);
        return;
    }

    // 그대로 확정하면 명령이 아니다. 명령은 앞의 안내를 지운다.
    const TerrainEditLayerEntry* entry = Find(layer);
    if (entry != nullptr && entry->alpha != Optional<float>(static_cast<float>(alpha))) {
        (void)mode_->EditLayers().SetAlpha(layer, static_cast<float>(alpha));
    }
}

void TerrainEditLayerCommands::EndAlpha() noexcept {
    if (!isDraggingAlpha_) {
        return;
    }

    isDraggingAlpha_ = false;
    alphaCell_ = {};
    if (mode_ != nullptr) {
        (void)mode_->EditLayers().EndAlpha();
    }
}

void TerrainEditLayerCommands::EndLostAlpha() noexcept {
    if (isDraggingAlpha_ && !alphaCell_.Lock()) {
        EndAlpha();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
