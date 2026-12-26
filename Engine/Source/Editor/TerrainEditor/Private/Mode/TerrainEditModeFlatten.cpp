// 지형 편집 모드의 Flatten 목표 높이: 고르기와 미리보기 격자(Docs/Design/Terrain 8.9.3절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainFlattenPreview.h"

#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>

namespace rocks {

namespace {

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView FlattenPickTitle("Pick Flatten Target");

} // namespace

bool TerrainEditMode::CanPickFlattenHeight() const noexcept {
    return kind_ == TerrainToolKind::Flatten && modes_.CanEdit() && target_->Info() != nullptr;
}

void TerrainEditMode::BeginFlattenPick() noexcept {
    if (pickedFlatten_ || !CanPickFlattenHeight()) {
        return;
    }

    FinishPress();
    if (const Optional<TerrainToolPreferences::Values> values = ReadValues()) {
        pickedFlatten_ = values->sculpt.flattenHeight;
        modes_.RequestUpdate();
    }
}

void TerrainEditMode::EndFlattenPick(bool isKept) noexcept {
    if (!pickedFlatten_) {
        return;
    }

    const float picked = *pickedFlatten_;
    pickedFlatten_ = {};
    const Optional<TerrainToolPreferences::Values> values =
        isKept ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    if (values) {
        TerrainSculptValues sculpt = values->sculpt;
        sculpt.flattenHeight = picked;
        SetSculptValues(*values, sculpt, FlattenPickTitle);
    }

    modes_.RequestUpdate();
}

bool TerrainEditMode::PressFlattenPick(const editor::EditorViewportView& view,
                                       const editor::EditorViewportPointer& pointer) noexcept {
    if (!pickedFlatten_ || !CanPickFlattenHeight() ||
        pointer.button != editor::EditorViewportButton::Left) {
        return false;
    }

    // 지형을 벗어난 누름은 마지막 값을 쓴다(UE).
    hoverPixel_ = pointer.pixel;
    hoverView_ = &view;
    RefreshHover(view);
    RefreshBrush();
    EndFlattenPick(true);
    press_ = Press::Ignored;
    return true;
}

void TerrainEditMode::NoteFlattenHover(const TerrainToolHit& hit) noexcept {
    if (kind_ != TerrainToolKind::Flatten) {
        return;
    }

    flattenCenter_ = hit.position;
    if (!pickedFlatten_) {
        return;
    }

    const double height = hover_->origin.z + hover_->direction.z * hit.distance;
    const Optional<double> stored = target_->StoredHeight(height);
    if (stored && static_cast<float>(*stored) != *pickedFlatten_) {
        pickedFlatten_ = static_cast<float>(*stored);
        // 패널의 칸이 따라온다.
        modes_.RequestUpdate();
    }
}

Result<void> TerrainEditMode::AppendFlattenPreview(editor::SceneViewElements& elements) noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    const Optional<Transform> frame = target_->Frame();
    const double spacing = target_->VertexSpacing();
    if (!values || !values->sculpt.usesFlattenHeight || !values->sculpt.showsFlattenPreview ||
        !flattenCenter_ || !frame || !(spacing > 0.0)) {
        return Result<void>::Success();
    }

    const TerrainSculptValues& sculpt = values->sculpt;
    return TerrainFlattenPreview::Append(
        {.frame = *frame,
         .center = *flattenCenter_,
         .brushRadius = static_cast<double>(sculpt.brushRadius) / spacing,
         .height = static_cast<double>(pickedFlatten_ ? *pickedFlatten_ : sculpt.flattenHeight)},
        elements);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
