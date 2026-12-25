#include "MaterialNodePicture.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

constexpr float NodeProblemIconSize = 24.0f;
constexpr LinearColor NodePictureTint{1.0f, 1.0f, 1.0f, 1.0f};

ui::Geometry NodePictureCenter(const ui::Geometry& area, float side) noexcept {
    const Vec2 size{side, side};
    const Vec2 at = (area.size - size) * 0.5f;
    return area.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {});
}

} // namespace

MaterialNodePicture::MaterialNodePicture(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MaterialNodePicture::~MaterialNodePicture() noexcept = default;

void MaterialNodePicture::ShowBrush(SharedPtr<ui::MaterialBrush> brush) noexcept {
    SetReason(Text());
    brush_ = Move(brush);
    hasProblem_ = false;
    InvalidatePaint();
}

void MaterialNodePicture::ShowProblem(const Text& reason) noexcept {
    brush_.Reset();
    hasProblem_ = true;
    SetReason(reason);
    InvalidatePaint();
}

void MaterialNodePicture::Clear() noexcept {
    SetReason(Text());
    brush_.Reset();
    hasProblem_ = false;
    InvalidatePaint();
}

void MaterialNodePicture::SetReason(const Text& reason) noexcept {
    // 처음부터 까닭이 없었으면 뗄 것도 없다.
    if (reason.IsEmpty() && !hasProblem_) {
        return;
    }

    if (auto set = ui::SetTextToolTip(*this, allocator_, shaper_, reason); !set) {
        Log::Warning(LogEditorMaterial, "The reason of a node preview could not be shown ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

bool MaterialNodePicture::TakePainted() noexcept {
    const bool painted = isPainted_;
    isPainted_ = false;
    return painted;
}

Vec2 MaterialNodePicture::ComputeDesiredSize(float) const noexcept {
    return {MaterialNodeBodySize, MaterialNodeBodySize};
}

Result<void> MaterialNodePicture::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    wasPainted_ = true;
    isPainted_ = true;
    const ui::Geometry area = NodePictureCenter(GetGeometry(), MaterialNodePictureSize);
    if (brush_ && brush_->IsRendererAlive()) {
        return list.TryAddBrush(area, brush_->MakeBrush(), NodePictureTint, layer);
    }

    const auto draw = [&](const ui::Geometry& at, const ui::StyleBrush& brush) noexcept {
        return list.TryAddBrush(at, brush.Resolve(list.Theme(), list.ColorContext()),
                                NodePictureTint, layer);
    };
    if (auto background = draw(area, ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
        !background || !hasProblem_) {
        return background;
    }

    return draw(NodePictureCenter(area, NodeProblemIconSize),
                ui::StyleBrush::Svg(ui::icons::Warning, {NodeProblemIconSize, NodeProblemIconSize},
                                    ui::ThemeSlot::Warning));
}

input::MouseCursor MaterialNodePicture::QueryMouseCursor(Vec2) const noexcept {
    return input::MouseCursor::Crosshair;
}

} // namespace rocks::editor
