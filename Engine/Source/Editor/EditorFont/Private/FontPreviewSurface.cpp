#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPreviewSurface.h"

#include <Core/Move.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

FontPreviewSurface::FontPreviewSurface(Allocator& allocator) noexcept
    : Grid(allocator), background_(*this, LinearColor(0.0f, 0.0f, 0.0f, 1.0f)),
      foreground_(*this, LinearColor(1.0f, 1.0f, 1.0f, 1.0f)) {
}

void FontPreviewSurface::BindColors(Delegate<LinearColor()>&& background,
                                    Delegate<LinearColor()>&& foreground) noexcept {
    background_.Assign(Move(background));
    foreground_.Assign(Move(foreground));
}

void FontPreviewSurface::ReleaseColors() noexcept {
    background_.Set(background_.Get());
    foreground_.Set(foreground_.Get());
}

ui::ColorRef FontPreviewSurface::GetForegroundColor() const noexcept {
    return ui::ColorRef::Specified(foreground_.Get());
}

Result<void> FontPreviewSurface::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::StyleBrush fill = ui::StyleBrush::Color(LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
    return list.TryAddBrush(GetGeometry(), fill.Resolve(list.Theme(), list.ColorContext()),
                            background_.Get(), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
