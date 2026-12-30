#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// Skeleton 트리와 viewport가 함께 다루는 항목의 종류다(Docs/Design/MeshEditor 17.3절).
enum class SkeletonItemKind : uint8 {
    Bone,
    VirtualBone,
    // 스켈레톤이 가진 소켓이다.
    SkeletonSocket,
    // 메시가 가진 소켓이다.
    MeshSocket
};

inline constexpr uint32 SkeletonItemKindCount = 4;

// 항목 하나를 가리킨다. 번호는 에셋이 바뀌면 달라지므로 종류와 이름으로 가리킨다(결정 MXD38).
struct SkeletonItemRef {
    SkeletonItemKind kind = SkeletonItemKind::Bone;
    Name name{};

    bool IsSocket() const noexcept {
        return kind == SkeletonItemKind::SkeletonSocket || kind == SkeletonItemKind::MeshSocket;
    }

    // 이름을 고칠 수 있는 종류인지다. 본의 이름은 임포트한 것이라 고치지 않는다.
    bool IsRenamable() const noexcept {
        return kind != SkeletonItemKind::Bone;
    }

    friend bool operator==(const SkeletonItemRef&, const SkeletonItemRef&) noexcept = default;
};

} // namespace rocks::editor
