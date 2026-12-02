#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogExpanderArrow{"UiFramework.ExpanderArrow"};

Brush SolidBrush() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

TreeView* FindTree(Element& from) noexcept {
    for (Element* node = from.Parent(); node; node = node->Parent()) {
        if (auto* tree = ElementCast<TreeView>(node)) {
            return tree;
        }
    }

    return nullptr;
}

} // namespace

ExpanderArrow::ExpanderArrow(Allocator& allocator) noexcept : Element(allocator) {
}

void ExpanderArrow::Bind(const TableItem& item) noexcept {
    item_ = item;
    InvalidateLayout();
}

const TableItem& ExpanderArrow::Item() const noexcept {
    return item_;
}

Result<void> ExpanderArrow::SetIndentAmount(float indent) noexcept {
    if (!math::IsFinite(indent) || indent < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    indent_ = indent;
    InvalidateLayout();
    return Result<void>::Success();
}

float ExpanderArrow::IndentAmount() const noexcept {
    return indent_;
}

void ExpanderArrow::SetBaseIndentLevel(uint32 level) noexcept {
    baseLevel_ = level;
    InvalidateLayout();
}

void ExpanderArrow::SetDrawWires(bool enabled) noexcept {
    wires_ = enabled;
    InvalidatePaint();
}

bool ExpanderArrow::DrawsWires() const noexcept {
    return wires_;
}

float ExpanderArrow::ArrowOffset() const noexcept {
    const uint32 nesting = item_.depth > baseLevel_ ? item_.depth - baseLevel_ : 0;
    return static_cast<float>(nesting) * indent_;
}

Vec2 ExpanderArrow::ComputeDesiredSize(float) const noexcept {
    return {ArrowOffset() + ExpanderArrowSize, ExpanderArrowSize};
}

Result<void> ExpanderArrow::PaintWires(PaintList& list, int32 layer) const noexcept {
    // UE SExpanderArrow::OnPaint 81–150행 값이다(NumLevels = 깊이 + 1).
    const Geometry& geometry = GetGeometry();
    const Vec2 size = geometry.size;
    LinearColor tint = ColorRef(ColorSource::Foreground).Resolve(list.Theme(), list.ColorContext());
    tint.a = ExpanderWireAlpha;
    const Brush brush = SolidBrush();
    const auto bar = [&](float x, float y, float w, float h) noexcept {
        if (w <= 0 || h <= 0) {
            return Result<void>::Success();
        }

        return list.TryAddBrush(geometry.MakeChild({w, h}, {1, 0, 0, 1, x, y}, {}, {}), brush, tint,
                                layer);
    };
    const uint32 levels = item_.depth + 1;
    const float half = size.y * 0.5f;
    auto painted = Result<void>::Success();
    for (uint32 level = 0; painted && level < levels && level < MaxTableWireDepth; ++level) {
        if ((item_.wires & (uint64{1} << level)) != 0) {
            painted = bar(indent_ * static_cast<float>(level) - ExpanderWireOffset, 0,
                          ExpanderWireThickness, size.y);
        }
    }

    if (painted && item_.lastChild) {
        painted = bar(indent_ * static_cast<float>(levels - 1) - ExpanderWireOffset, 0,
                      ExpanderWireThickness, half + ExpanderWireThickness * 0.5f);
    }

    if (painted && item_.expanded && item_.hasChildren) {
        painted = bar(indent_ * static_cast<float>(levels) - ExpanderWireOffset,
                      half - ExpanderWireThickness * 0.5f, ExpanderWireThickness,
                      half + ExpanderWireThickness * 0.5f);
    }

    if (painted && levels > 1) {
        const float leaf = item_.hasChildren ? ExpanderLeafWireInset : 0.0f;
        const float start = static_cast<float>(levels - 1) * indent_;
        painted = bar(start + ExpanderWireThickness - ExpanderWireOffset,
                      (size.y - ExpanderWireThickness) * 0.5f,
                      size.x - start - ExpanderWireThickness - leaf, ExpanderWireThickness);
    }

    return painted;
}

Result<void> ExpanderArrow::OnPaint(PaintList& list, int32 layer) const noexcept {
    auto painted = wires_ ? PaintWires(list, layer) : Result<void>::Success();
    if (!painted || !item_.hasChildren) {
        return painted;
    }

    // TreeArrow 그림(Foreground·올림 ForegroundHover)에 SubduedForeground를 곱한다(UE 52행).
    const ThemeColors& theme = list.Theme();
    const LinearColor base =
        theme.Get(hovered_ ? ThemeSlot::ForegroundHover : ThemeSlot::Foreground);
    const LinearColor subdued =
        ColorRef(ColorSource::SubduedForeground).Resolve(theme, list.ColorContext());
    Brush arrow = SolidBrush();
    arrow.vectorImage = item_.expanded ? icons::CaretDown : icons::CaretRight;
    arrow.imageSize = {ExpanderArrowSize, ExpanderArrowSize};
    const Geometry& geometry = GetGeometry();
    const float y = (geometry.size.y - ExpanderArrowSize) * 0.5f;
    return list.TryAddBrush(geometry.MakeChild({ExpanderArrowSize, ExpanderArrowSize},
                                               {1, 0, 0, 1, ArrowOffset(), y}, {}, {}),
                            arrow, base * subdued, layer);
}

PointerReply ExpanderArrow::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Up && pressed_ &&
        event.button == input::MouseButton::Left) {
        pressed_ = false;
        return {.handled = true};
    }

    if (event.type != PointerEventType::Down || event.button != input::MouseButton::Left ||
        !item_.hasChildren) {
        return Element::OnPointerEvent(event);
    }

    // 화살표 칸 안의 누름만이다(들여쓰기 자리는 행 누름으로 넘긴다).
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return Element::OnPointerEvent(event);
    }

    const Vec2 local = inverse.Apply(event.position);
    const float left = ArrowOffset();
    if (local.x < left || local.x >= left + ExpanderArrowSize) {
        return Element::OnPointerEvent(event);
    }

    pressed_ = true;
    TreeView* tree = FindTree(*this);
    if (!tree) {
        Log::Warning(LogExpanderArrow, "The expander arrow for key {Key} is not inside a tree view",
                     item_.key);
        return {.handled = true};
    }

    const Application* app = Application::Find(*this);
    const bool shift = app && app->IsShiftDown(event.userId);
    const bool expand = !item_.expanded;
    auto toggled = shift ? tree->SetExpandedRecursive(item_.key, expand)
                         : tree->SetExpanded(item_.key, expand);
    if (!toggled) {
        Log::Warning(LogExpanderArrow, "The tree item {Key} could not be toggled: {Error}",
                     item_.key, ErrorCodeName(toggled.Error()));
    }

    return {.handled = true};
}

void ExpanderArrow::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    hovered_ = true;
    InvalidatePaint();
}

void ExpanderArrow::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    hovered_ = false;
    InvalidatePaint();
}

AccessibleRole ExpanderArrow::GetAccessibleRole() const noexcept {
    return AccessibleRole::Button;
}

AccessibleState ExpanderArrow::GetAccessibleState() const noexcept {
    AccessibleState state;
    if (item_.hasChildren) {
        state.expanded = item_.expanded;
    }

    return state;
}

} // namespace rocks::ui
