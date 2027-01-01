#include <UiCore/Element.h>
#include <UiCore/SlotPlacement.h>

namespace rocks::ui {

namespace {

// 여백 안쪽 시작에서의 위치다. 가운데는 UE AlignChild와 같이 여백 차이의 절반만큼 더 민다: UE는
// 여백을 포함한 칸 기준 (칸 - 자식) / 2 + 앞 여백 - 뒤 여백이다(LayoutUtils.h 664행 — 47.6절).
float SlotOffset(StackAlignment alignment, float remaining, float before, float after) noexcept {
    if (alignment == StackAlignment::End) {
        return remaining;
    }

    return alignment == StackAlignment::Center ? (remaining + before - after) * 0.5f : 0;
}

} // namespace

bool SlotPlacement::IsValid() const noexcept {
    return padding.IsFinite() && padding.x >= 0 && padding.y >= 0 && padding.z >= 0 &&
           padding.w >= 0 && horizontal <= StackAlignment::End && vertical <= StackAlignment::End;
}

bool SlotPlacement::IsIdentity() const noexcept {
    return padding == Vec4{} && horizontal == StackAlignment::Fill &&
           vertical == StackAlignment::Fill;
}

Vec2 SlotPlacement::PaddedSize(Vec2 desired) const noexcept {
    return desired + Vec2{padding.x + padding.z, padding.y + padding.w};
}

Geometry SlotPlacement::PlaceChild(Vec2 natural, const Geometry& area,
                                   FlowDirection flow) const noexcept {
    // RTL이면 여백 좌우와 가로 Start·End를 바꾼다(UE LayoutPaddingWithFlow·AlignmentArrangeResult).
    const bool rightToLeft = flow == FlowDirection::RightToLeft;
    const Vec4 p = rightToLeft ? Vec4{padding.z, padding.y, padding.x, padding.w} : padding;
    StackAlignment along = horizontal;
    if (rightToLeft && along == StackAlignment::Start) {
        along = StackAlignment::End;
    } else if (rightToLeft && along == StackAlignment::End) {
        along = StackAlignment::Start;
    }

    const Vec2 available{math::Max(0.0f, area.size.x - p.x - p.z),
                         math::Max(0.0f, area.size.y - p.y - p.w)};
    const Vec2 extent{
        along == StackAlignment::Fill ? available.x : math::Min(available.x, natural.x),
        vertical == StackAlignment::Fill ? available.y : math::Min(available.y, natural.y)};
    const Vec2 pos{p.x + SlotOffset(along, available.x - extent.x, p.x, p.z),
                   p.y + SlotOffset(vertical, available.y - extent.y, p.y, p.w)};
    return area.MakeChild(extent, {1, 0, 0, 1, pos.x, pos.y}, {}, {});
}

Result<void> SlotPlacement::ArrangeChild(Element& child, const Geometry& area,
                                         FlowDirection flow) const noexcept {
    Vec2 natural = child.GetDesiredSize();
    if (horizontal != StackAlignment::Fill || vertical != StackAlignment::Fill) {
        const float width = math::Max(0.0f, area.size.x - padding.x - padding.z);
        natural = child.MeasureToPlace(width, horizontal == StackAlignment::Fill);
    }

    return child.ArrangeIfNeeded(PlaceChild(natural, area, flow));
}

} // namespace rocks::ui
