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
    MeshSocket,
    // 쓰는 쪽이 본 아래에 더한 행이다(SkeletonModel::SetExtras). 이름 대신 number로 가린다.
    Extra
};

inline constexpr uint32 SkeletonItemKindCount = 5;

// 항목 하나를 가리킨다. 모델의 항목 번호는 에셋이 바뀌면 달라지므로 종류와 이름으로 가리킨다(결정
// MXD38).
struct SkeletonItemRef {
    SkeletonItemKind kind = SkeletonItemKind::Bone;
    // Extra는 비어 있다.
    Name name{};
    // Extra를 쓰는 쪽이 나눠 준 번호다. 다른 종류는 0이다.
    uint32 number = 0;

    // 자세가 있는 종류인지다.
    bool IsJoint() const noexcept {
        return kind == SkeletonItemKind::Bone || kind == SkeletonItemKind::VirtualBone;
    }

    bool IsSocket() const noexcept {
        return kind == SkeletonItemKind::SkeletonSocket || kind == SkeletonItemKind::MeshSocket;
    }

    // 이름을 고칠 수 있는 종류인지다. 본의 이름은 임포트한 것이라 고치지 않는다. Extra는 더한 쪽이
    // 정하므로 여기서는 거짓이다.
    bool IsRenamable() const noexcept {
        return kind == SkeletonItemKind::VirtualBone || IsSocket();
    }

    friend bool operator==(const SkeletonItemRef&, const SkeletonItemRef&) noexcept = default;
};

} // namespace rocks::editor
