#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 부르는 노드의 속성에 적힌 함수다(ControlRigCallFunctionProperties).
struct ControlRigCallTarget {
    // 비어 있으면 노드가 있는 rig다.
    Guid rig;
    // 비어 있으면 함수가 없거나 읽을 수 없는 속성이다. 그런 노드는 컴파일이 진단한다.
    Guid function;

    // 오류: 할당 실패.
    static Result<ControlRigCallTarget> Read(Span<const uint8> properties,
                                             Allocator& allocator) noexcept;
};

} // namespace rocks
