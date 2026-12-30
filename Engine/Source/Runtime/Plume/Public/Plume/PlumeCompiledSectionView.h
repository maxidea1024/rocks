#pragma once

#include <Core/Containers/Span.h>
#include <Plume/PlumeCompiledSection.h>

namespace rocks {

// 쓸 구역 하나다. bytes는 쓰는 동안만 유효하면 된다.
struct PlumeCompiledSectionView {
    PlumeCompiledSection kind = PlumeCompiledSection::SystemScripts;
    Span<const uint8> bytes;
};

} // namespace rocks
