#pragma once

#include <Meta/TypeSchema.h>

namespace rocks::detail {

// 메모리와 wire의 표현이 같아 그대로 복사하는 잎인지다. 값 검사가 없는 종류만이다(bool과 폭이 좁은
// 정수, enum은 멤버 함수로 읽고 쓴다). 대상은 little-endian이다(Base/Endian.h).
inline bool IsCopiedLeaf(ValueKind kind) noexcept {
    return kind == ValueKind::Float32 || kind == ValueKind::Float64 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64 || kind == ValueKind::Int64;
}

} // namespace rocks::detail
