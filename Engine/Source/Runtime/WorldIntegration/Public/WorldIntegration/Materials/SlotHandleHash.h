#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Hash/TypeHash.h>

namespace rocks {

// 삽입 텍스처의 lane slot(render::RenderHandle::slot)을 키로 쓰는 HashMap의 해시다.
struct SlotHandleHash {
    uint64 operator()(const SlotHandle& value) const noexcept {
        return MixHash((static_cast<uint64>(value.generation) << 32) | value.index);
    }
};

} // namespace rocks
