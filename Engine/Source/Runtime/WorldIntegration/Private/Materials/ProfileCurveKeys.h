#pragma once

#include <CurveAssets/ColorCurveSource.h>

namespace rocks::detail {

// profile의 색 곡선에 쓸 값이 있는가다(커브 에셋이나 r·g·b 키). 없으면 profile의 기본 곡선을 쓴다.
inline bool HasColorCurve(const ColorCurveSource& source) noexcept {
    return source.HasAsset() || !source.r.Keys().IsEmpty() || !source.g.Keys().IsEmpty() ||
           !source.b.Keys().IsEmpty();
}

} // namespace rocks::detail
