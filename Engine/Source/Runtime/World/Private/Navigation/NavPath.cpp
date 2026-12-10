// 경로 값 형식이다(Docs/Design/Navigation 3.2절·4.6절 NV2a).
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavPathResult.h>

namespace rocks {

NavPath::NavPath(Allocator& allocator) noexcept : points(allocator) {
}

double NavPath::Length() const noexcept {
    double length = 0.0;
    for (usize i = 1; i < points.Size(); ++i) {
        length += (points[i].location - points[i - 1].location).Length();
    }

    return length;
}

NavPathResult::NavPathResult(Allocator& allocator) noexcept : path(allocator) {
}

} // namespace rocks
