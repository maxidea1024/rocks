#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

namespace rocks::detail {

// 모든 값이 유한하면 true다. T는 IsFinite()가 있는 벡터다.
template <typename T>
bool AreFinite(Span<const T> values) noexcept {
    for (const T& value : values) {
        if (!value.IsFinite()) {
            return false;
        }
    }

    return true;
}

// 번호 수가 3의 배수이고 모두 vertexCount보다 작으면 true다.
inline bool AreTriangleIndices(Span<const uint32> indices, usize vertexCount) noexcept {
    if (indices.Size() % 3 != 0) {
        return false;
    }

    for (const uint32 index : indices) {
        if (index >= vertexCount) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::detail
