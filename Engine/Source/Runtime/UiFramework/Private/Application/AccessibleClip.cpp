#include "AccessibleClip.h"

namespace rocks::ui {

namespace {

// base 안에서 box만큼 남긴 영역이다.
AccessibleClip::Area Narrow(const AccessibleClip::Area& base, const Box2<float>& box) noexcept {
    AccessibleClip::Area next{.box = box, .limited = true, .empty = base.empty};
    if (base.limited && !base.empty) {
        auto shared = box.TryIntersection(base.box);
        next.empty = !shared;
        if (shared) {
            next.box = shared.Value();
        }
    }

    return next;
}

} // namespace

bool AccessibleClip::Cut(const Box2<float>& bounds, Box2<float>& visible) const noexcept {
    const Area cut = Narrow(area, bounds);
    visible = cut.box;
    return !cut.empty && cut.box.min.x < cut.box.max.x && cut.box.min.y < cut.box.max.y;
}

Result<AccessibleClip> AccessibleClip::Below(const Element& element) const noexcept {
    const ElementClipping clipping = element.GetEffectiveClipping();
    if (clipping == ElementClipping::Inherit) {
        return Result<AccessibleClip>::Success(*this);
    }

    auto bounds = element.ClipGeometry().WindowBounds();
    if (!bounds) {
        return Result<AccessibleClip>::Failure(bounds.Error());
    }

    AccessibleClip next = *this;
    next.area =
        Narrow(clipping == ElementClipping::ClipToBoundsWithoutIntersecting ? barrier : area,
               bounds.Value());
    if (clipping == ElementClipping::ClipToBoundsAlways) {
        next.barrier = next.area;
    }

    return Result<AccessibleClip>::Success(next);
}

} // namespace rocks::ui
