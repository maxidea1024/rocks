#pragma once

#include <Object/ObjectHandle.h>

namespace rocks::detail {

// weak 객체 handle의 칸 표현이다(ErasedSlot::guid — high = registry, low = slot << 32 |
// generation). 칸을 쓰는 코드(codec·경로·값 자리)가 모두 이 두 함수를 쓴다.
inline Guid ErasedSlotGuidOf(ObjectHandle handle) noexcept {
    return Guid{handle.registry, (uint64{handle.slot} << 32) | handle.generation};
}

inline ObjectHandle ErasedSlotHandleOf(const Guid& guid) noexcept {
    ObjectHandle handle;
    handle.registry = guid.high;
    handle.slot = static_cast<uint32>(guid.low >> 32);
    handle.generation = static_cast<uint32>(guid.low);
    return handle;
}

} // namespace rocks::detail
