// 지형 패널의 스크립트 brush 묶음이 부르는 명령(Docs/Design/Terrain 18.10.2절).
#include "TerrainScriptBrushCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Mode/TerrainEditMode.h"
#include "../../ScriptBrush/TerrainScriptBrushEditing.h"
#include "../../ScriptBrush/TerrainScriptBrushEntry.h"
#include "../../ScriptBrush/TerrainScriptBrushList.h"

#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

const TerrainScriptBrushEntry* TerrainScriptBrushCommands::Find(ObjectHandle brush) const noexcept {
    return mode_ != nullptr ? mode_->ScriptBrushList().Find(brush) : nullptr;
}

Result<void> TerrainScriptBrushCommands::SyncToolTip(ui::Element& cell, Text& shown,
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

bool TerrainScriptBrushCommands::IsSelected(ObjectHandle brush) const noexcept {
    return mode_ != nullptr && mode_->IsScriptBrushSelected(brush);
}

void TerrainScriptBrushCommands::Select(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        mode_->SelectScriptBrush(brush);
    }
}

void TerrainScriptBrushCommands::ToggleVisible(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().ToggleVisible(brush);
    }
}

void TerrainScriptBrushCommands::ToggleAffects(ObjectHandle brush,
                                               TerrainBrushTarget target) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().ToggleAffects(brush, target);
    }
}

void TerrainScriptBrushCommands::ShowOnly(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().ShowOnly(brush);
    }
}

void TerrainScriptBrushCommands::Update(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        mode_->ScriptBrushes().Update(brush);
    }
}

bool TerrainScriptBrushCommands::IsLocked() const noexcept {
    return mode_ != nullptr && mode_->ScriptBrushList().IsLayerLocked();
}

void TerrainScriptBrushCommands::Duplicate(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().Duplicate(brush);
    }
}

void TerrainScriptBrushCommands::Remove(ObjectHandle brush) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->ScriptBrushes().Remove(brush);
    }
}

// --- 차례

bool TerrainScriptBrushCommands::CanMove() const noexcept {
    return mode_ != nullptr && mode_->CanEditLevel() && !IsLocked();
}

bool TerrainScriptBrushCommands::GoesBelow(ObjectHandle brush, ObjectHandle target) const noexcept {
    return mode_ != nullptr &&
           mode_->ScriptBrushList().IndexOf(brush) < mode_->ScriptBrushList().IndexOf(target);
}

void TerrainScriptBrushCommands::MoveTo(ObjectHandle brush, ObjectHandle target) noexcept {
    if (mode_ != nullptr && brush != target && Find(target) != nullptr) {
        (void)mode_->ScriptBrushes().Reorder(brush, mode_->ScriptBrushList().IndexOf(target));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
