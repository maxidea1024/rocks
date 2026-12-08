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
    // 다른 항목에 다시 묶이면 앞 누름은 잊는다.
    if (item.key != item_.key) {
        pressed_ = false;
    }

    item_ = item;
    InvalidateLayout();
}

const TableItem& ExpanderArrow::Item() const noexcept {
    return item_;
}

Result<void> ExpanderArrow::SetIndentAmount(Optional<float> indent) noexcept {
    if (indent && (!math::IsFinite(*indent) || *indent < 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    indentExplicit_ = static_cast<bool>(indent);
    const float value = indent ? *indent : FindMetric(ExpanderArrowIndentMetric);
    if (value != indent_) {
        indent_ = value;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void ExpanderArrow::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (indentExplicit_) {
        return;
    }

    const float indent = host.Metric(ExpanderArrowIndentMetric);
    if (indent != indent_) {
        indent_ = indent;
        InvalidateLayout();
    }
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
    // level 0은 그리지 않는다 — UE SExpanderArrow::OnPaint(89–120행)는 level 0부터 그리지만 그
    // 막대는 x = −ExpanderWireOffset(행 밖)이라 보이지 않는다(같은 화면, 그리기 명령만 줄임
    // — 26.5절).
    for (uint32 level = 1; painted && level < levels && level < MaxTableWireDepth; ++level) {
        if ((item_.wires & (uint64{1} << level)) != 0) {
            painted = bar(indent_ * static_cast<float>(level) - ExpanderWireOffset, 0,
                          ExpanderWireThickness, size.y);
        }
    }

    if (painted && levels > 1 && item_.lastChild) {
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

    TreeView* tree = FindTree(*this);
    if (!tree) {
        Log::Warning(LogExpanderArrow, "The expander arrow for key {Key} is not inside a tree view",
                     item_.key);
        return {.handled = true};
    }

    // 누름을 잡아 그 올림을 이 화살표가 받는다(밖에서 떼도 — 행이 엉뚱한 올림을 받지 않게).
    pressed_ = true;

    const Application* app = Application::Find(*this);
    const bool shift = app && app->IsShiftDown(event.userId);
    const bool expand = !item_.expanded;
    auto toggled = shift ? tree->SetExpandedRecursive(item_.key, expand)
                         : tree->SetExpanded(item_.key, expand);
    if (!toggled) {
        Log::Warning(LogExpanderArrow, "The tree item {Key} could not be toggled: {Error}",
                     item_.key, ErrorCodeName(toggled.Error()));
    }

    return {.handled = true, .capture = true};
}

void ExpanderArrow::OnPointerCaptureLost(PointerSource source, uint32 user,
                                         uint32 pointer) noexcept {
    Element::OnPointerCaptureLost(source, user, pointer);
    pressed_ = false;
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
