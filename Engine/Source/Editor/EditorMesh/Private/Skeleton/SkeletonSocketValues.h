#pragma once

#include "../Sockets/SocketFields.h"

#include <Animation/Skeleton.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 고른 소켓들이 함께 가진 값이다(Docs/Design/MeshEditor 17.8절 2). 서로 다르면 비어 있다.
struct SharedBoneSocketValues {
    Optional<Name> name;
    Optional<Name> bone;
    Optional<double> components[SocketFieldCount][SocketComponentCount];
    Optional<bool> alwaysAnimated;
    // 하나라도 기본값이 아닌 필드다.
    bool changed[SocketFieldCount] = {};
    bool alwaysAnimatedChanged = false;
};

// sockets가 비면 모든 값이 비어 있다.
SharedBoneSocketValues ShareBoneSocketValues(Span<const BoneSocket> sockets) noexcept;

} // namespace rocks::editor
