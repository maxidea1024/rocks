#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// 읽지 못한 소스다. 이것이 있는 셀은 굽지 않는다. 멀리서만 물체가 빠지기 때문이다.
struct HlodMissingSource {
    explicit HlodMissingSource(Allocator& allocator) noexcept : component(allocator) {
    }

    // LevelStreamingOwners::cells의 번호다.
    uint32 cell = 0;
    Guid actor;
    String component;
    // 열지 못한 메시다. 다른 까닭이면 비어 있을 수 있다.
    AssetId mesh;
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks
