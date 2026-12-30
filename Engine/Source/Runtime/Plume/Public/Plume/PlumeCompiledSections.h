#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeCompiledSection.h>

namespace rocks {

// 읽은 컴파일 결과의 구역 표다. 각 Span은 읽은 byte 안을 가리키므로 그 byte보다 오래 쓰지 않는다.
// 없는 구역은 빈 Span이다. Get의 kind는 PlumeCompiledSection의 선언 값이어야 한다(밖이면 assert).
struct PlumeCompiledSections {
    Span<const uint8> sections[PlumeCompiledSectionCount];

    Span<const uint8> Get(PlumeCompiledSection kind) const noexcept {
        ROCKS_ASSERT(static_cast<uint32>(kind) >= 1 &&
                     static_cast<uint32>(kind) <= PlumeCompiledSectionCount);
        return sections[static_cast<uint32>(kind) - 1];
    }
};

} // namespace rocks
