#pragma once

#include <Base/Types.h>

namespace rocks {

// 본별 pose 섞기의 공간 선택이다(Docs/Design/AnimationRuntime 7.9.4절, UE
// EBlendPosesPerBoneFilterFlags). RootSpaceRotation이 있으면 MeshSpaceRotation은 무시한다.
enum class PerBoneBlendFlags : uint32 {
    None = 0,
    // 회전을 mesh 공간에서 섞는다.
    MeshSpaceRotation = 1u << 0,
    // scale을 mesh 공간에서 섞는다.
    MeshSpaceScale = 1u << 1,
    // 회전을 root 공간(루트 회전 제외)에서 섞는다.
    RootSpaceRotation = 1u << 2
};

constexpr PerBoneBlendFlags operator|(PerBoneBlendFlags left, PerBoneBlendFlags right) noexcept {
    return static_cast<PerBoneBlendFlags>(static_cast<uint32>(left) | static_cast<uint32>(right));
}

// flags에 flag가 있으면 참이다.
constexpr bool HasPerBoneBlendFlag(PerBoneBlendFlags flags, PerBoneBlendFlags flag) noexcept {
    return (static_cast<uint32>(flags) & static_cast<uint32>(flag)) != 0;
}

} // namespace rocks
