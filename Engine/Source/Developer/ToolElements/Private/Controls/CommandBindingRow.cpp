#include <ToolElements/Controls/CommandBindingRow.h>

#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>

#include <Core/Math/MathUtility.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

CommandBindingRow::CommandBindingRow(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> CommandBindingRow::Initialize(CommandBindingRowKind kind, uint32 depth,
                                           const Text& label, const SharedPtr<Element>& content,
                                           Vec4 padding) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!content || !padding.IsFinite() || padding.x < 0 || padding.y < 0 || padding.z < 0 ||
        padding.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = TryAddChild(content); !added) {
        return added;
    }

    kind_ = kind;
    depth_ = depth;
    padding_ = padding;
    label_ = label.Clone();
    content_ = content;
    return Result<void>::Success();
}

CommandBindingRowKind CommandBindingRow::Kind() const noexcept {
    return kind_;
}

Vec4 CommandBindingRow::Padding() const noexcept {
    return padding_;
}

AccessibleRole CommandBindingRow::GetAccessibleRole() const noexcept {
    return kind_ == CommandBindingRowKind::Command ? AccessibleRole::ListItem
                                                   : AccessibleRole::Group;
}

Text CommandBindingRow::DefaultAccessibleText() const noexcept {
    return label_.Clone();
}

Vec2 CommandBindingRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = content_ ? content_->GetDesiredSize() : Vec2{};
    return {content.x + padding_.x + padding_.z,
            math::Max(PropertyGridRowMinHeight, content.y + padding_.y + padding_.w)};
}

Result<void> CommandBindingRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_) {
        return Result<void>::Success();
    }

    const Vec2 size{math::Max(0.0f, geometry.size.x - padding_.x - padding_.z),
                    math::Max(0.0f, geometry.size.y - padding_.y - padding_.w)};
    return content_->ArrangeIfNeeded(
        GetGeometry().MakeChild(size, {1, 0, 0, 1, padding_.x, padding_.y}, {}, {}));
}

Result<void> CommandBindingRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 범주는 Header 띠, 나머지는 깊이별 Panel이고 오르면 Header다(UE 디테일 행 — PropertyGridRow와
    // 같은 색·구분선).
    const ThemeColors& theme = list.Theme();
    const bool header = kind_ == CommandBindingRowKind::Category || hoverCount_ > 0;
    const LinearColor background =
        PropertyGridDepthColor(theme.Get(header ? ThemeSlot::Header : ThemeSlot::Panel), depth_);
    const Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBox({geometry, background, layer});
    if (painted) {
        const float y = math::Max(0.0f, geometry.size.y - PropertyGridRowSeparator);
        painted = list.TryAddBox({geometry.MakeChild({geometry.size.x, PropertyGridRowSeparator},
                                                     {1, 0, 0, 1, 0, y}, {}, {}),
                                  theme.Get(ThemeSlot::Recessed), layer});
    }

    if (!painted) {
        return painted;
    }

    return Element::OnPaint(list, layer);
}

void CommandBindingRow::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    if (++hoverCount_ == 1 && kind_ != CommandBindingRowKind::Category) {
        InvalidatePaint();
    }
}

void CommandBindingRow::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    if (hoverCount_ > 0 && --hoverCount_ == 0 && kind_ != CommandBindingRowKind::Category) {
        InvalidatePaint();
    }
}

} // namespace rocks::ui
