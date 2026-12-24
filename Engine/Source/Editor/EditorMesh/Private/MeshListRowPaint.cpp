#include "MeshListRowPaint.h"

#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::editor {

namespace mesh_list_row_paint_file {

namespace {

constexpr float HoveredOpacity = 0.45f;
constexpr float AlternateOpacity = 0.65f;

} // namespace

} // namespace mesh_list_row_paint_file

using namespace mesh_list_row_paint_file;

Result<void> PaintMeshListRow(ui::PaintList& list, const ui::Geometry& geometry,
                              const MeshListRowLook& look, int32 layer) noexcept {
    ui::StyleBrush background;
    if (look.selected) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (look.hovered) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = HoveredOpacity;
    } else if (look.alternate) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = AlternateOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(geometry, background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
