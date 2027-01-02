#pragma once

#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <HlodBuild/HlodStandInProblem.h>
#include <Object/AssetId.h>

namespace rocks {

// 대신 하나가 실패한 까닭이다. 나머지 대신은 계속 굽는다.
struct HlodStandInFailure {
    explicit HlodStandInFailure(Allocator& allocator) noexcept : builder(allocator) {
    }

    HlodStandInProblem problem = HlodStandInProblem::None;
    ErrorCode error = ErrorCode::None;
    // 까닭이 된 층이나 메시다. 없으면 비어 있다.
    AssetId asset;
    // 찾거나 부른 빌더의 이름이다.
    String builder;
};

} // namespace rocks
