#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 미리 만들기 요청 하나의 번호다. PipelineCache::Request가 주고, 그 캐시의 Readiness에만 쓴다. 기본
// 값은 어느 요청도 아니어서 Readiness가 Missing이다.
struct PipelineTicket {
    uint64 serial = 0;

    friend constexpr bool operator==(const PipelineTicket&,
                                     const PipelineTicket&) noexcept = default;
};

} // namespace rocks::render
