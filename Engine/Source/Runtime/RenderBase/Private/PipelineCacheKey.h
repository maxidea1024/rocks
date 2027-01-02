#pragma once

#include "PipelineStateRecord.h"

#include <Core/Hash/ContentHash.h>

namespace rocks::render {

// 캐시 항목의 키다(Docs/Design/RenderBase 9.7절). 셰이더 코드의 해시와 등록한 상태다. 같은 상태는
// 등록할 때 하나로 모이므로 주소만 견준다. 크기가 고정이라 찾는 동안 할당하지 않는다.
struct PipelineCacheKey {
    // 나머지를 채운 뒤 부른다.
    void UpdateHash() noexcept;

    friend bool operator==(const PipelineCacheKey& left, const PipelineCacheKey& right) noexcept {
        return left.state == right.state && left.code == right.code &&
               left.pixelCode == right.pixelCode;
    }

    // VS나 CS의 코드와 PS의 코드다(compute면 둘이 같다).
    ContentHash code{};
    ContentHash pixelCode{};
    // compute면 null이다. 상태를 모두 셰이더의 바인딩 layout에서 만들므로 키는 CS의 코드 하나다.
    const PipelineStateRecord* state = nullptr;
    uint64 hash = 0;
};

} // namespace rocks::render
