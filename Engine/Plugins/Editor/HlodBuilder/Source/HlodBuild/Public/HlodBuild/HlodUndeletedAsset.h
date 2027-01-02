#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 지우는 규칙이 지우지 못한 에셋이다.
struct HlodUndeletedAsset {
    explicit HlodUndeletedAsset(Allocator& allocator) noexcept
        : path(allocator), referencers(allocator) {
    }

    String path;
    ErrorCode error = ErrorCode::None;
    // 이 에셋을 쓰고 있어 지우지 못하게 한 에셋의 경로다.
    Array<String> referencers;
};

} // namespace rocks
