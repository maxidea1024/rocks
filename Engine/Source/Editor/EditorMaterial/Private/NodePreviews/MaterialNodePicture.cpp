#include "MaterialNodePicture.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float NodeProblemIconSize = 24.0f;
constexpr LinearColor NodePictureTint{1.0f, 1.0f, 1.0f, 1.0f};
// 값 툴팁이 보이는 채널 수의 상한이다.
constexpr uint32 NodeValueChannels = 3;
constexpr usize NodeValueCells = static_cast<usize>(MaterialNodeValueSide) * MaterialNodeValueSide;
constexpr usize NodeValueTextCapacity = 64;

// 0 이상 1 미만인 자리의 칸이다.
usize NodeValueCell(float uv) noexcept {
    const auto cell = static_cast<uint32>(uv * static_cast<float>(MaterialNodeValueSide));
    return math::Min(cell, MaterialNodeValueSide - 1);
}

ui::Geometry NodePictureCenter(const ui::Geometry& area, float side) noexcept {
    const Vec2 size{side, side};
    const Vec2 at = (area.size - size) * 0.5f;
    return area.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {});
}

} // namespace

MaterialNodePicture::MaterialNodePicture(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), values_(allocator),
      valueText_(allocator) {
}

MaterialNodePicture::~MaterialNodePicture() noexcept = default;

void MaterialNodePicture::ShowBrush(SharedPtr<ui::MaterialBrush> brush) noexcept {
    SetReason(Text());
    brush_ = Move(brush);
    hasProblem_ = false;
    // 앞 그림의 값은 새 값이 올 때까지 둔다(UE도 다음 읽기가 끝날 때 바꾼다).
    OfferValueToolTip(true);
    InvalidatePaint();
}

void MaterialNodePicture::ShowProblem(const Text& reason) noexcept {
    brush_.Reset();
    ClearValues();
    OfferValueToolTip(false);
    hasProblem_ = true;
    SetReason(reason);
    InvalidatePaint();
}

void MaterialNodePicture::Clear() noexcept {
    SetReason(Text());
    brush_.Reset();
    ClearValues();
    OfferValueToolTip(false);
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

Result<void> MaterialNodePicture::SetValues(Array<LinearColor>&& values,
                                            uint32 components) noexcept {
    if (values.Size() != NodeValueCells) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    values_ = Move(values);
    valueComponents_ = components;
    RefreshValueText();
    return Result<void>::Success();
}

void MaterialNodePicture::ClearValues() noexcept {
    values_.Clear();
    RefreshValueText();
}

void MaterialNodePicture::OfferValueToolTip(bool offers) noexcept {
    if (offersValue_ == offers) {
        return;
    }

    ToolTipFactory factory;
    if (offers) {
        factory = ToolTipFactory::CreateLambda([this]() noexcept { return MakeValueToolTip(); });
    }

    if (auto set = SetOwnToolTipFactory(Move(factory)); !set) {
        Log::Warning(LogEditorMaterial, "The value of a node preview could not be shown ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    offersValue_ = offers;
}

Result<SharedPtr<ui::Element>> MaterialNodePicture::MakeValueToolTip() noexcept {
    using ToolTipResult = Result<SharedPtr<ui::Element>>;
    // 값이 아직 없어도 상자를 감춘 채 연다. 값이 오면 그때 보인다.
    auto label = ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()),
                                    ui::ToolTipTextSize(*this));
    if (!label) {
        return ToolTipResult::Failure(label.Error());
    }

    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!tip) {
        return ToolTipResult::Failure(tip.Error());
    }

    if (auto made = tip.Value()->Construct({.text = label.Value()}); !made) {
        return ToolTipResult::Failure(made.Error());
    }

    if (auto shown = ShowValueText(*tip.Value(), *label.Value()); !shown) {
        return ToolTipResult::Failure(shown.Error());
    }

    valueTip_ = WeakPtr<ui::ToolTip>(tip.Value());
    valueLabel_ = WeakPtr<ui::TextLabel>(label.Value());
    return ToolTipResult::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

void MaterialNodePicture::RefreshValueText() noexcept {
    StringBuilder<NodeValueTextCapacity> text(allocator_);
    Result<void> written = Result<void>::Success();
    if (brush_ && hoverUv_ && HasValues()) {
        const LinearColor& value = values_[NodeValueCell(hoverUv_->y) * MaterialNodeValueSide +
                                           NodeValueCell(hoverUv_->x)];
        const float channels[NodeValueChannels] = {value.r, value.g, value.b};
        for (uint32 index = 0; index < math::Min(valueComponents_, NodeValueChannels) && written;
             ++index) {
            written = text.TryAppendFormat("{}{:.2g}", index > 0 ? StringView(", ") : StringView(),
                                           channels[index]);
        }
    }

    if (written && text.View() == valueText_.View()) {
        return;
    }

    if (written) {
        written = valueText_.TryAssign(text.View());
    }

    const SharedPtr<ui::ToolTip> tip = valueTip_.Lock();
    const SharedPtr<ui::TextLabel> label = valueLabel_.Lock();
    if (written && tip && label) {
        written = ShowValueText(*tip, *label);
    }

    if (!written) {
        Log::Warning(LogEditorMaterial, "The value of a node preview could not be shown ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

Result<void> MaterialNodePicture::ShowValueText(ui::ToolTip& tip,
                                                ui::TextLabel& label) const noexcept {
    if (valueText_.IsEmpty()) {
        tip.SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    tip.SetVisibility(ui::Visibility::Visible);
    return ui::BindPlainLabel(label, shaper_, Text::FromValue(valueText_.View()),
                              ui::ToolTipTextSize(*this));
}

void MaterialNodePicture::OnMouseEnter(uint32) noexcept {
    isHovered_ = true;
    ++hoverCount_;
}

void MaterialNodePicture::OnMouseLeave(uint32) noexcept {
    isHovered_ = false;
    hoverUv_.Reset();
    ClearValues();
}

ui::PointerReply MaterialNodePicture::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::AffineTransform2D inverse;
    if (event.type != ui::PointerEventType::Move || !GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const Vec2 size{MaterialNodePictureSize, MaterialNodePictureSize};
    const Vec2 at = inverse.Apply(event.position) - (GetGeometry().size - size) * 0.5f;
    const bool isInside = at.x >= 0.0f && at.y >= 0.0f && at.x < size.x && at.y < size.y;
    hoverUv_ = isInside ? Optional<Vec2>(at / size) : Optional<Vec2>();
    RefreshValueText();
    return {};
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
