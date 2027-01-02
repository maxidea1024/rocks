#include <ToolElements/Docking/DockManager.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "DockTabHeader.h"
#include "DockTabLooks.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogDockArea{"ToolElements.DockArea"};

// 도킹 안내 타일: 패널 안 다섯 칸의 간격 상한·나눔, 바깥 칸 반 크기 상한·나눔, 가장자리 판정
// 폭 상한·비율이다.
constexpr float GuideStepMax = 32.0f;
constexpr float GuideStepDivisions = 3.0f;
constexpr float OuterTileHalfMax = 15.0f;
constexpr float OuterTileDivisions = 8.0f;
constexpr float DropEdgeMax = 8.0f;
constexpr float DropEdgeRatio = 0.05f;

// 탭 머리가 하나도 없을 때의 탭 줄 높이다(Normal 10pt 한 줄 + UE 탭 여백과 비슷한 값).
constexpr float EmptyTabHeight = 22;
constexpr float Divider = 5;
constexpr float DragThreshold = 5;

bool Contains(const Box2<float>& box, Vec2 p) noexcept {
    return p.x >= box.min.x && p.x < box.max.x && p.y >= box.min.y && p.y < box.max.y;
}

Geometry ChildGeometry(const Geometry& parent, Vec2 pos, Vec2 size) noexcept {
    return parent.MakeChild(size, {1, 0, 0, 1, pos.x, pos.y}, {}, {});
}

Result<void> Fill(PaintList& list, const Geometry& geometry, const Box2<float>& rect,
                  LinearColor color, int32 layer) noexcept {
    if (rect.max.x <= rect.min.x || rect.max.y <= rect.min.y) {
        return Result<void>::Success();
    }

    return list.TryAddBox({ChildGeometry(geometry, rect.min, rect.max - rect.min), color, layer});
}

constexpr DockSide GuideSides[] = {DockSide::Center, DockSide::Left, DockSide::Right, DockSide::Top,
                                   DockSide::Bottom};

// 표시와 히트 테스트가 작은 패널에서도 같은 다섯 영역을 사용한다.
Box2<float> GuideTile(Box2<float> bounds, DockSide side, float tabHeight) noexcept {
    bounds.min.y = math::Min(bounds.min.y + tabHeight, bounds.max.y);
    const Vec2 size = bounds.max - bounds.min;
    const float step = math::Min(GuideStepMax, math::Min(size.x, size.y) / GuideStepDivisions);
    Vec2 center = bounds.min + size * 0.5f;
    switch (side) {
    case DockSide::Left:
        center.x -= step;
        break;
    case DockSide::Right:
        center.x += step;
        break;
    case DockSide::Top:
        center.y -= step;
        break;
    case DockSide::Bottom:
        center.y += step;
        break;
    case DockSide::Center:
        break;
    }

    const Vec2 half{step * 0.46f, step * 0.46f};
    return {center - half, center + half};
}

Box2<float> PlacementRect(Box2<float> rect, DockSide side, float gap) noexcept {
    const Vec2 center = rect.min + (rect.max - rect.min) * 0.5f;
    const float dx = math::Min(gap, rect.max.x - rect.min.x) * 0.5f;
    const float dy = math::Min(gap, rect.max.y - rect.min.y) * 0.5f;
    switch (side) {
    case DockSide::Left:
        rect.max.x = center.x - dx;
        break;
    case DockSide::Right:
        rect.min.x = center.x + dx;
        break;
    case DockSide::Top:
        rect.max.y = center.y - dy;
        break;
    case DockSide::Bottom:
        rect.min.y = center.y + dy;
        break;
    case DockSide::Center:
        break;
    }

    return rect;
}

constexpr DockSide OuterSides[] = {DockSide::Left, DockSide::Right, DockSide::Top,
                                   DockSide::Bottom};

// bounds는 사이드바를 뺀 독 내용 자리다.
Box2<float> OuterTile(Box2<float> bounds, DockSide side) noexcept {
    const Vec2 size = bounds.Size();
    const float half = math::Min(OuterTileHalfMax, math::Min(size.x, size.y) / OuterTileDivisions);
    const float inset = half * 1.4f;
    Vec2 center = size * 0.5f;
    switch (side) {
    case DockSide::Left:
        center.x = inset;
        break;
    case DockSide::Right:
        center.x = size.x - inset;
        break;
    case DockSide::Top:
        center.y = inset;
        break;
    case DockSide::Bottom:
        center.y = size.y - inset;
        break;
    case DockSide::Center:
        break;
    }

    const Vec2 extent{half, half};
    center += bounds.min;
    return {center - extent, center + extent};
}

DockSide OuterSide(Box2<float> bounds, Vec2 local) noexcept {
    for (DockSide side : OuterSides) {
        if (Contains(OuterTile(bounds, side), local)) {
            return side;
        }
    }

    const Vec2 size = bounds.Size();
    const Vec2 point = local - bounds.min;

    const float dx = math::Min(point.x, size.x - point.x);
    const float dy = math::Min(point.y, size.y - point.y);
    const float edge = math::Min(DropEdgeMax, math::Min(size.x, size.y) * DropEdgeRatio);
    if (math::Min(dx, dy) >= edge) {
        return DockSide::Center;
    }

    if (dx < dy) {
        return point.x < size.x * 0.5f ? DockSide::Left : DockSide::Right;
    }

    return point.y < size.y * 0.5f ? DockSide::Top : DockSide::Bottom;
}

Result<void> PaintGuide(PaintList& list, const Geometry& geometry, Box2<float> tile, DockSide side,
                        bool selected, int32 layer) noexcept {
    const LinearColor face =
        selected ? LinearColor{0.05f, 0.30f, 0.72f, 1} : LinearColor{0.045f, 0.075f, 0.12f, 1};
    auto result = Fill(list, geometry, tile, face, layer);
    if (!result) {
        return result;
    }

    const Vec2 inset = tile.Size() * 0.22f;
    tile.min += inset;
    tile.max -= inset;
    result = Fill(list, geometry, tile, {0.18f, 0.24f, 0.32f, 1}, layer);
    return result ? Fill(list, geometry, PlacementRect(tile, side, 0), {0.68f, 0.85f, 1, 1}, layer)
                  : Move(result);
}

} // namespace

Vec2 DockManager::MeasureNode(SlotHandle handle) const noexcept {
    if (handle.IsNull()) {
        return {};
    }

    const Node& node = nodes_[handle];
    if (node.kind == Kind::Stack) {
        if (node.tabs.IsEmpty()) {
            return {};
        }

        const Tab& tab = tabs_[node.tabs[node.selected]];
        const Vec2 content = tab.content->GetDesiredSize();
        if (node.hideTabWell) {
            return content;
        }

        const float maxWidth = tabStyle_.maxTabSize.x;
        float width = TabGap() * static_cast<float>(node.tabs.Size() - 1);
        for (usize i : node.tabs) {
            width += math::Min(tabs_[i].header->GetDesiredSize().x, maxWidth);
        }

        return {math::Max(width, content.x), TabHeight() + content.y};
    }

    // 접은 탭만 남은 가지는 자리도 분할선도 없다.
    if (!HasDocked(node.first) || !HasDocked(node.second)) {
        return MeasureNode(HasDocked(node.first) ? node.first : node.second);
    }

    const Vec2 a = MeasureNode(node.first);
    const Vec2 b = MeasureNode(node.second);
    return node.kind == Kind::Horizontal ? Vec2(a.x + Divider + b.x, math::Max(a.y, b.y))
                                         : Vec2(math::Max(a.x, b.x), a.y + Divider + b.y);
}

void DockManager::SetTabWellInset(float inset) noexcept {
    const float next = math::IsFinite(inset) ? math::Max(inset, 0.0f) : 0.0f;
    if (next != tabWellInset_) {
        tabWellInset_ = next;
        InvalidateLayout();
    }
}

float DockManager::TabHeight() const noexcept {
    float height = 0;
    for (const auto& tab : tabs_) {
        // 숨긴 묶음과 접은 탭의 머리는 트리 밖이라 원하는 크기가 갱신되지 않는다 — 세지 않는다.
        const Node* stack = nodes_.Find(tab.stack);
        if (tab.header && tab.sidebar == DockSidebarSide::None && stack && !stack->hideTabWell) {
            height = math::Max(height, tab.header->GetDesiredSize().y);
        }
    }

    return math::Min(height > 0 ? height : EmptyTabHeight, tabStyle_.maxTabSize.y);
}

void DockManager::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const DockTabStyle& next = FindStyleOfLook(host, look_);
    if (tabStyle_ == next) {
        return;
    }

    // 탭 줄 높이·간격이 이 값을 쓴다 — 다시 재고 그린다.
    tabStyle_ = next;
    InvalidateLayout();
    InvalidatePaint();
}

float DockManager::TabGap() const noexcept {
    return tabStyle_.tabGap;
}

Vec2 DockManager::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = MeasureNode(root_);
    return {content.x + SidebarSpan(DockSidebarSide::Left) + SidebarSpan(DockSidebarSide::Right),
            content.y};
}

Result<void> DockManager::Arrange(const Geometry& geometry) noexcept {
    if (!geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SetGeometry(geometry);
    // 문맥 메뉴 anchor는 원점에 크기 0으로 둔다(메뉴 자리는 OpenAt 지점이다).
    if (contextAnchor_ && contextAnchor_->Parent() == this) {
        auto placed = contextAnchor_->ArrangeIfNeeded(ChildGeometry(geometry, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    const float left = math::Min(SidebarSpan(DockSidebarSide::Left), geometry.size.x);
    const float right = math::Max(left, geometry.size.x - SidebarSpan(DockSidebarSide::Right));
    contentBounds_ = {{left, 0.0f}, {right, geometry.size.y}};
    if (root_.IsNull()) {
        return Result<void>::Success();
    }

    if (!HasDocked(root_)) {
        // 탭을 모두 접었다. 첫 묶음이 빈자리를 맡아 끌어 놓기를 받는다.
        HideSubtree(root_);
        nodes_[FirstStackIn(root_)].bounds = contentBounds_;
    } else if (auto placed = ArrangeNode(root_, contentBounds_.min, contentBounds_.Size());
               !placed) {
        return placed;
    }

    return ArrangeSidebars();
}

Result<void> DockManager::ArrangeNode(SlotHandle handle, Vec2 origin, Vec2 size) noexcept {
    Node& node = nodes_[handle];
    node.bounds = {origin, origin + size};
    if (node.kind == Kind::Stack) {
        if (node.hideTabWell) {
            // 탭 줄 높이를 내용에 준다. 머리는 트리 밖이라 머리 자리를 비운다(누름·끌어 놓기 판정이
            // 보지 않는다). "Show Tabs" 단추는 묶음 왼쪽 위에 원하는 크기로 둔다(33.20절).
            for (usize i : node.tabs) {
                tabs_[i].headerBounds = {};
            }

            if (const UnhideButton* unhide = FindUnhideButton(handle)) {
                auto placed = unhide->button->ArrangeIfNeeded(
                    ChildGeometry(GetGeometry(), origin, unhide->button->GetDesiredSize()));
                if (!placed) {
                    return placed;
                }
            }

            return tabs_[node.tabs[node.selected]].content->ArrangeIfNeeded(
                ChildGeometry(GetGeometry(), origin, size));
        }

        const float height = math::Min(TabHeight(), size.y);
        // 이름이 보이는 탭은 모두 같은 너비고, 줄이 모자라면 함께 줄어든다(UE
        // SDockingTabWell::ComputeChildSize). 이름을 숨긴 탭은 늘 제 폭이다.
        const float gap = TabGap();
        const auto count = static_cast<float>(node.tabs.Size());
        const bool isFirst = origin == contentBounds_.min;
        const float inset = isFirst ? math::Min(tabWellInset_, size.x) : 0.0f;
        const float shared =
            math::Clamp((size.x - inset + gap) / count - gap, 0.0f, tabStyle_.maxTabSize.x);
        float x = origin.x + inset;
        for (usize i : node.tabs) {
            auto& tab = tabs_[i];
            const bool nameHidden = StaticElementCast<DockTabHeader>(*tab.header).IsNameHidden();
            const float width = nameHidden ? tab.header->GetDesiredSize().x : shared;
            const Vec2 headerSize{width, height};
            tab.headerBounds = {{x, origin.y}, {x + width, origin.y + height}};
            auto arranged = tab.header->ArrangeIfNeeded(
                ChildGeometry(GetGeometry(), tab.headerBounds.min, headerSize));
            if (!arranged) {
                return arranged;
            }

            x += width + gap;
        }

        const Vec2 position{origin.x, origin.y + height};
        return tabs_[node.tabs[node.selected]].content->ArrangeIfNeeded(
            ChildGeometry(GetGeometry(), position, {size.x, size.y - height}));
    }

    // 접은 탭만 남은 가지는 자리를 내준다. 비율은 그대로라 되돌리면 폭이 돌아온다.
    if (!HasDocked(node.first) || !HasDocked(node.second)) {
        const bool first = HasDocked(node.first);
        node.handle = {};
        HideSubtree(first ? node.second : node.first);
        return ArrangeNode(first ? node.first : node.second, origin, size);
    }

    const bool horizontal = node.kind == Kind::Horizontal;
    const float extent = horizontal ? size.x : size.y;
    const float gap = math::Min(extent, Divider);
    const float available = extent - gap;
    const float first = available * node.fraction;
    Vec2 firstSize = size;
    Vec2 secondSize = size;
    Vec2 secondOrigin = origin;
    if (horizontal) {
        firstSize.x = first;
        secondSize.x = available - first;
        secondOrigin.x += first + gap;
        node.handle = {{origin.x + first, origin.y}, {secondOrigin.x, origin.y + size.y}};
    } else {
        firstSize.y = first;
        secondSize.y = available - first;
        secondOrigin.y += first + gap;
        node.handle = {{origin.x, origin.y + first}, {origin.x + size.x, secondOrigin.y}};
    }

    auto arranged = ArrangeNode(node.first, origin, firstSize);
    if (!arranged) {
        return arranged;
    }

    return ArrangeNode(node.second, secondOrigin, secondSize);
}

Result<void> DockManager::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 탭 줄은 TabWellBrush, 내용은 ContentAreaBrush, 패널 사이 틈은 탭 줄과 같은 바탕이다(UE
    // "Docking.Tab"·"Docking.MajorTab"). 탭 자체는 DockTabHeader가 그린다.
    const DockTabStyle& style = tabStyle_;
    const ThemeColors& theme = list.Theme();
    const StyleColorContext context = list.ColorContext();
    const auto paint = [&](const StyleBrush& brush, Box2<float> rect) noexcept {
        if (brush.mode == BrushMode::None || rect.max.x <= rect.min.x || rect.max.y <= rect.min.y) {
            return Result<void>::Success();
        }

        return list.TryAddBrush(ChildGeometry(GetGeometry(), rect.min, rect.max - rect.min),
                                brush.Resolve(theme, context), {1, 1, 1, 1}, layer);
    };
    // 사이드바와 그 틈은 탭 줄과 같은 바탕이다.
    const Vec2 area = GetGeometry().size;
    auto strip = paint(style.tabWell, {{}, {contentBounds_.min.x, area.y}});
    if (strip) {
        strip = paint(style.tabWell, {{contentBounds_.max.x, 0.0f}, area});
    }

    if (!strip) {
        return strip;
    }

    const float tabHeight = TabHeight();
    for (const auto& node : nodes_) {
        if (node.kind != Kind::Stack) {
            auto painted = paint(style.tabWell, node.handle);
            if (!painted) {
                return painted;
            }

            continue;
        }

        // 탭이 모두 접힌 영역의 빈자리는 온통 탭 줄 바탕이다.
        const float split =
            node.tabs.IsEmpty()
                ? node.bounds.max.y
                : math::Min(node.bounds.min.y + (node.hideTabWell ? 0.0f : tabHeight),
                            node.bounds.max.y);
        auto painted = paint(style.tabWell, {node.bounds.min, {node.bounds.max.x, split}});
        if (painted) {
            painted = paint(style.contentArea, {{node.bounds.min.x, split}, node.bounds.max});
        }

        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> DockManager::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    const Node* node = nodes_.Find(target_);
    if (!node && previewOwner_ && root_.IsNull()) {
        return Fill(list, GetGeometry(), {{}, GetGeometry().size}, {0.10f, 0.42f, 0.90f, 0.38f},
                    layer);
    }

    if ((!node && !showOuterGuides_) || (!dragging_ && !previewOwner_)) {
        return Result<void>::Success();
    }

    if (node) {
        auto rect = PlacementRect(node->bounds, side_, Divider);
        if (insertion_ != MaxSize) {
            const auto& tab =
                tabs_[node->tabs[insertion_ < node->tabs.Size() - 1 ? insertion_
                                                                    : node->tabs.Size() - 1]];
            rect = tab.headerBounds;
            const float x = insertion_ == node->tabs.Size() ? rect.max.x : rect.min.x;
            rect.min.x = math::Max(node->bounds.min.x, x - 1);
            rect.max.x = math::Min(node->bounds.max.x, x + 2);
        }

        auto painted = Fill(list, GetGeometry(), rect, {0.10f, 0.42f, 0.90f, 0.38f}, layer);
        if (!painted) {
            return painted;
        }

        // 빈 묶음은 통째로 받는다 — 나눌 쪽이 없다.
        if (node->kind == Kind::Stack && !node->tabs.IsEmpty()) {
            for (DockSide side : GuideSides) {
                auto result = PaintGuide(list, GetGeometry(),
                                         GuideTile(node->bounds, side, WellHeight(*node)), side,
                                         insertion_ == MaxSize && side_ == side, layer);
                if (!result) {
                    return result;
                }
            }
        }
    }

    if (showOuterGuides_) {
        for (DockSide side : OuterSides) {
            auto result = PaintGuide(list, GetGeometry(), OuterTile(contentBounds_, side), side,
                                     target_ == root_ && side_ == side, layer);
            if (!result) {
                return result;
            }
        }
    }

    return Result<void>::Success();
}

bool DockManager::LocalPoint(Vec2 window, Vec2& local) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    local = inverse.Apply(window);
    return local.IsFinite();
}

bool DockManager::IsOnlyDockedTab(usize index) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        const Tab& tab = tabs_[i];
        if (i != index && !tab.stack.IsNull() && tab.sidebar == DockSidebarSide::None) {
            return false;
        }
    }

    return true;
}

void DockManager::UpdateTarget(Vec2 local) noexcept {
    target_ = {};
    insertion_ = MaxSize;
    side_ = DockSide::Center;
    // 서랍에 가려진 묶음에는 놓지 않는다.
    if (IsOverSidebar(GetGeometry().render.Apply(local), local)) {
        showOuterGuides_ = false;
        return;
    }

    // 보이는 탭이 끄는 탭 하나뿐이면 옮길 자리가 없다. 닫히거나 접힌 탭의 묶음은 화면에 없으므로
    // 그 둘레로 옮기지 않는다.
    if (dragTab_ != MaxSize && IsOnlyDockedTab(dragTab_)) {
        showOuterGuides_ = false;
        return;
    }

    showOuterGuides_ = !root_.IsNull() && nodes_[root_].kind != Kind::Stack && HasDocked(root_) &&
                       Contains(contentBounds_, local);
    if (showOuterGuides_) {
        // 바깥 가이드는 포인터 아래 패널보다 우선하며 창 전체를 분할한다.
        side_ = OuterSide(contentBounds_, local);
        if (side_ != DockSide::Center) {
            target_ = root_;
            return;
        }
    }

    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        const Node& node = *it;
        if (node.kind != Kind::Stack || !Contains(node.bounds, local)) {
            continue;
        }

        target_ = it.Handle();
        if (dragTab_ != MaxSize && tabs_[dragTab_].stack == target_ && node.tabs.Size() == 1) {
            target_ = {};
            return;
        }

        if (node.tabs.IsEmpty()) {
            return;
        }

        if (local.y < node.bounds.min.y + WellHeight(node)) {
            insertion_ = node.tabs.Size();
            for (usize i = 0; i < node.tabs.Size(); ++i) {
                const auto& box = tabs_[node.tabs[i]].headerBounds;
                if (local.x < box.min.x + (box.max.x - box.min.x) * 0.5f) {
                    insertion_ = i;
                    break;
                }
            }

            return;
        }

        for (DockSide side : GuideSides) {
            if (Contains(GuideTile(node.bounds, side, WellHeight(node)), local)) {
                side_ = side;
                return;
            }
        }

        const Vec2 relative = (local - node.bounds.min) / (node.bounds.max - node.bounds.min);
        const float x = math::Min(relative.x, 1.0f - relative.x);
        const float y = math::Min(relative.y, 1.0f - relative.y);
        if (math::Min(x, y) < 0.25f) {
            if (x < y) {
                side_ = relative.x < 0.5f ? DockSide::Left : DockSide::Right;
            } else {
                side_ = relative.y < 0.5f ? DockSide::Top : DockSide::Bottom;
            }
        }

        return;
    }
}

Result<void> DockManager::AcceptDrop(DockManager& source, StringView id,
                                     Vec2 windowPoint) noexcept {
    if (tabMode_ == DockTabMode::Fixed || source.tabMode_ == DockTabMode::Fixed) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (this == &source || !source.IsOpen(id) || !GetGeometry().Contains(windowPoint)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spawning_ || source.spawning_ || dragTab_ != MaxSize || !dragSplit_.IsNull()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (FindTab(id) != MaxSize) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Vec2 local;
    if (!LocalPoint(windowPoint, local)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    UpdateTarget(local);
    const auto target = target_;
    const auto insertion = insertion_;
    const auto side = side_;
    EndDrag();
    if (target.IsNull() && !root_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source.Transfer(source.FindTab(id), *this, target, side, insertion);
}

void DockManager::ClearTarget() noexcept {
    if (!target_.IsNull() || showOuterGuides_ || (previewOwner_ && root_.IsNull())) {
        InvalidatePaint();
    }

    target_ = {};
    insertion_ = MaxSize;
    showOuterGuides_ = false;
}

void DockManager::ReleasePreview() noexcept {
    if (previewWindow_ && previewWindow_->previewOwner_ == this) {
        previewWindow_->ClearTarget();
        previewWindow_->previewOwner_ = nullptr;
    }

    previewWindow_.Reset();
}

Vec2 DockManager::TrackTarget(Vec2 point, Vec2 local) noexcept {
    dragPosition_ = point;
    Vec2 destinationPoint = point;
    SharedPtr<DockManager> window;
    if (windowHitTest_.IsBound()) {
        window = windowHitTest_.Execute(point, destinationPoint);
        overDesktop_ = !window;
    } else {
        overDesktop_ = !GetGeometry().Contains(point);
    }

    DockManager* destination = window && window.Get() != this ? window.Get() : nullptr;
    if (previewWindow_.Get() != destination) {
        ReleasePreview();
    }

    DockManager* area = this;
    if (destination || overDesktop_) {
        ClearTarget();
        if (!destination || destination->tabMode_ == DockTabMode::Fixed ||
            destination->dragTab_ != MaxSize || !destination->dragSplit_.IsNull() ||
            (destination->previewOwner_ && destination->previewOwner_ != this) ||
            destination->FindTab(tabs_[dragTab_].id.View()) != MaxSize ||
            !destination->LocalPoint(destinationPoint, local)) {
            ReleasePreview();
            return destinationPoint;
        }

        if (!previewWindow_) {
            previewWindow_ = Move(window);
            destination->previewOwner_ = this;
            if (destination->root_.IsNull()) {
                destination->InvalidatePaint();
            }
        }

        area = destination;
    }

    const auto previousTarget = area->target_;
    const auto previousSide = area->side_;
    const auto previousInsertion = area->insertion_;
    const bool hadOuterGuides = area->showOuterGuides_;
    area->UpdateTarget(local);
    if (area->target_ != previousTarget || area->side_ != previousSide ||
        area->insertion_ != previousInsertion || area->showOuterGuides_ != hadOuterGuides) {
        area->InvalidatePaint();
    }

    return destinationPoint;
}

void DockManager::EndDrag() noexcept {
    ReleasePreview();
    ClearTarget();
    previewOwner_ = nullptr;
    overDesktop_ = false;
    dragTab_ = MaxSize;
    dragSplit_ = {};
    dragging_ = false;
}

SlotHandle DockManager::FindSplitter(Vec2 local) const noexcept {
    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        if (it->kind != Kind::Stack && Contains(it->handle, local)) {
            return it.Handle();
        }
    }

    return {};
}

input::MouseCursor DockManager::QueryMouseCursor(Vec2 position) const noexcept {
    if (dragTab_ != MaxSize || previewOwner_) {
        return input::MouseCursor::Arrow;
    }

    SlotHandle handle = dragSplit_;
    if (handle.IsNull()) {
        Vec2 local;
        if (LocalPoint(position, local) && !IsOverSidebar(position, local)) {
            handle = FindSplitter(local);
        }
    }

    if (const auto* split = nodes_.Find(handle)) {
        return split->kind == Kind::Horizontal ? input::MouseCursor::ResizeHorizontal
                                               : input::MouseCursor::ResizeVertical;
    }

    return input::MouseCursor::Arrow;
}

PointerReply DockManager::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    Vec2 local;
    if (previewOwner_ || dragTab_ != MaxSize || !dragSplit_.IsNull() ||
        !LocalPoint(event.position, local)) {
        return {};
    }

    // 탭 머리 오른쪽 누름은 탭 문맥 메뉴다(UE SDockTab::OnMouseButtonDown — 누를 때 연다). 셰이퍼가
    // 없으면 메뉴 없이 넘긴다(33.20절).
    // 사이드바 단추도 자기 메뉴를 연다(44.4.4절 5).
    const bool overSidebar = IsOverSidebar(event.position, local);
    // 묶음 안을 누르면(어느 단추든) 그 앞 탭이 지금 쓰는 탭이 된다(UE
    // SDockingTabStack::OnMouseButtonDown). 안쪽 독 영역이 나중에 받으므로 가장 안쪽이 남는다.
    if (const usize pressed = overSidebar ? OpenDrawerAt(event.position) : ForegroundTabAt(local);
        pressed != MaxSize) {
        MakeTabCurrent(pressed);
    }

    if (event.source == PointerSource::Mouse && event.button == input::MouseButton::Right) {
        const usize tab = !textShaper_  ? MaxSize
                          : overSidebar ? SidebarTabAt(event.position)
                                        : ContextTabAt(local);
        if (tab == MaxSize) {
            return {};
        }

        if (auto opened = OpenTabContextMenu(tabs_[tab].id.View(), local, event.userId); !opened) {
            Log::Warning(LogDockArea, "The context menu of tab '{Tab}' could not open: {Error}",
                         tabs_[tab].id.View(), ErrorCodeName(opened.Error()));
        }

        return {.handled = true};
    }

    // 사이드바 단추와 서랍의 누름은 그 요소가 받는다(서랍 아래 탭·분할선을 잡지 않는다).
    if (overSidebar) {
        return {};
    }

    const bool middle =
        event.source == PointerSource::Mouse && event.button == input::MouseButton::Middle;
    if (!middle && event.source == PointerSource::Mouse &&
        event.button != input::MouseButton::Left) {
        return {};
    }

    if (!middle) {
        dragSplit_ = FindSplitter(local);
    }

    if (const auto* split = nodes_.Find(dragSplit_)) {
        handleOffset_ = split->kind == Kind::Horizontal ? local.x - split->handle.min.x
                                                        : local.y - split->handle.min.y;
    } else {
        for (const Node& node : nodes_) {
            for (usize i : node.tabs) {
                if (!Contains(tabs_[i].headerBounds, local)) {
                    continue;
                }

                if (!middle && StaticElementCast<DockTabHeader>(*tabs_[i].header)
                                   .IsCloseButtonAt(event.position)) {
                    return {};
                }

                if (middle) {
                    return {.handled = static_cast<bool>(CloseTab(tabs_[i].id.View()))};
                }

                if (auto activated = ActivateTab(tabs_[i].id.View()); !activated) {
                    Log::Warning(LogDockArea, "Tab '{Tab}' could not be activated: {Error}",
                                 tabs_[i].id.View(), ErrorCodeName(activated.Error()));
                }

                MakeTabCurrent(i);

                if (tabMode_ == DockTabMode::Fixed) {
                    return {.handled = true};
                }

                dragTab_ = i;
                break;
            }

            if (dragTab_ != MaxSize) {
                break;
            }
        }
    }

    if (dragTab_ == MaxSize && dragSplit_.IsNull()) {
        return {};
    }

    source_ = event.source;
    user_ = event.userId;
    pointer_ = event.pointerId;
    press_ = local;
    ++gesture_;
    return {.handled = true, .capture = true};
}

PointerReply DockManager::OnPointerEvent(const PointerEvent& event) noexcept {
    if ((dragTab_ == MaxSize && dragSplit_.IsNull()) || source_ != event.source ||
        user_ != event.userId || pointer_ != event.pointerId) {
        return {};
    }

    if (event.type == PointerEventType::Up && source_ == PointerSource::Mouse &&
        event.button != input::MouseButton::Left) {
        return {};
    }

    Vec2 local;
    if (event.type == PointerEventType::Cancel || !LocalPoint(event.position, local)) {
        EndDrag();
        return {.handled = true, .releaseCapture = true};
    }

    if (event.type != PointerEventType::Move && event.type != PointerEventType::Up) {
        return {.handled = true};
    }

    if (Node* split = nodes_.Find(dragSplit_)) {
        const bool horizontal = split->kind == Kind::Horizontal;
        const Vec2 size = split->bounds.max - split->bounds.min;
        const float available = (horizontal ? size.x : size.y) - Divider;
        if (available > 0) {
            const float pos =
                horizontal ? local.x - split->bounds.min.x : local.y - split->bounds.min.y;
            const float fraction =
                math::Clamp((pos - handleOffset_) / available, MinDockShare, MaxDockShare);
            if (split->fraction != fraction) {
                split->fraction = fraction;
                InvalidateArrangement();
            }
        }
    } else if (dragTab_ != MaxSize) {
        if (math::Max(math::Abs(local.x - press_.x), math::Abs(local.y - press_.y)) >=
                DragThreshold &&
            !dragging_) {
            dragging_ = true;
            // 끄는 동안에는 지금 쓰는 탭이 없다(UE FDockingDragOperation).
            DockTabHeader::ClearCurrent();
        }

        if (dragging_) {
            const Vec2 destinationPoint = TrackTarget(event.position, local);
            if (event.type == PointerEventType::Up && previewWindow_) {
                auto destination = previewWindow_;
                const usize tab = dragTab_;
                EndDrag();
                MakeTabCurrent(tab);
                (void)destination->AcceptDrop(*this, tabs_[tab].id.View(), destinationPoint);
                return {.handled = true, .releaseCapture = true};
            }
        }
    }

    if (event.type == PointerEventType::Up) {
        // 놓으면 끌던 탭이 다시 지금 쓰는 탭이다.
        if (dragging_ && dragTab_ != MaxSize) {
            MakeTabCurrent(dragTab_);
        }

        if (dragging_ && !target_.IsNull()) {
            (void)Place(dragTab_, target_, side_, insertion_);
        } else if (dragging_ && dragTab_ != MaxSize && overDesktop_ && externalDrop_.IsBound()) {
            const usize tab = dragTab_;
            externalDrop_.Execute(tabs_[tab].id.View(), event.position);
            EndDrag();
            return {.handled = true, .releaseCapture = true};
        }

        EndDrag();
        return {.handled = true, .releaseCapture = true};
    }

    return {.handled = true};
}

void DockManager::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (source_ == source && user_ == user && pointer_ == pointer) {
        EndDrag();
    }
}

void DockManager::OnFocusMovedWithin(uint32, const Element& focused) noexcept {
    // 초점 경로에서 이 영역의 바로 아래 자식을 찾는다.
    const Element* child = &focused;
    while (child != nullptr && child->Parent() != this) {
        child = child->Parent();
    }

    if (child == nullptr) {
        return;
    }

    for (const Node& node : nodes_) {
        for (usize i : node.tabs) {
            if (tabs_[i].header.Get() == child || tabs_[i].content.Get() == child) {
                MakeTabCurrent(node.tabs[node.selected]);
                return;
            }
        }
    }

    if (const usize tab = FindSidebarTab(child); tab != MaxSize && tabs_[tab].sidebarOpen) {
        MakeTabCurrent(tab);
    }
}

void DockManager::MakeTabCurrent(usize index) noexcept {
    if (tabs_[index].header) {
        StaticElementCast<DockTabHeader>(*tabs_[index].header).MakeCurrent();
    }
}

bool DockManager::IsCurrentTab(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index != MaxSize && tabs_[index].header &&
           StaticElementCast<DockTabHeader>(*tabs_[index].header).IsCurrent();
}

usize DockManager::ForegroundTabAt(Vec2 local) const noexcept {
    for (const Node& node : nodes_) {
        if (node.kind == Kind::Stack && !node.tabs.IsEmpty() && Contains(node.bounds, local)) {
            return node.tabs[node.selected];
        }
    }

    return MaxSize;
}

usize DockManager::ContextTabAt(Vec2 local) const noexcept {
    if (const usize tab = TabAtHeader(local); tab != MaxSize) {
        return tab;
    }

    // 탭 줄의 빈 곳은 앞 탭의 메뉴를 연다(UE TabWellRightClicked).
    for (const Node& node : nodes_) {
        if (node.kind == Kind::Stack && !node.tabs.IsEmpty() && Contains(node.bounds, local) &&
            local.y < node.bounds.min.y + WellHeight(node)) {
            return node.tabs[node.selected];
        }
    }

    return MaxSize;
}

} // namespace rocks::ui
