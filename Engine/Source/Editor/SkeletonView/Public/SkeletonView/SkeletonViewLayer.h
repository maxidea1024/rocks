#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 너무 많아 그리지 않을 수 있는 것들이다. 경고 줄의 차례다.
enum class SkeletonViewLayer : uint8 {
    Sockets,
    Bones,
    BoneNames
};
inline constexpr uint32 SkeletonViewLayerCount = 3;

// 여럿을 한 값에 담을 때의 bit다.
constexpr uint32 SkeletonViewLayerBit(SkeletonViewLayer layer) noexcept {
    return 1u << static_cast<uint32>(layer);
}

} // namespace rocks::editor
