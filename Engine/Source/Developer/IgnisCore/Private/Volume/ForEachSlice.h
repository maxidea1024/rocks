#pragma once

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>

namespace rocks::ignis {

// 0..count를 size개씩 묶어 나누고 body(번호)를 부른다. 하나하나가 짧은 일에 쓴다.
template <class Body>
ErrorCode ForEachSlice(BakeWorkSplitter& splitter, usize count, usize size,
                       const Body& body) noexcept {
    return splitter.ForEach((count + size - 1) / size, [&](usize slice) noexcept {
        const usize end = math::Min(count, (slice + 1) * size);
        for (usize index = slice * size; index < end; ++index) {
            body(index);
        }

        return ErrorCode::None;
    });
}

} // namespace rocks::ignis
