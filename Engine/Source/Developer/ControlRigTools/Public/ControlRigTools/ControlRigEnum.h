#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphPinValue.h>

namespace rocks {

// 핀이 쓰는 열거형 하나다. 글을 모두 복사해 가지므로 열거형을 준 모듈이 내려가도 된다.
struct ControlRigEnum {
    explicit ControlRigEnum(Allocator& allocator) noexcept
        : name(allocator), pinTypeName(allocator), arrayPinTypeName(allocator), texts(allocator),
          entries(allocator) {
    }

    // 전체 이름이다. 예: "rocks::RigSpace"
    String name;
    // 문서에 저장하는 핀 타입의 이름이다. 예: "Enum:rocks::RigSpace"
    String pinTypeName;
    String arrayPinTypeName;
    // 열거자마다 코드의 이름과 화면의 이름이 번갈아 온다.
    Array<String> texts;
    // 화면이 고르게 하는 값들이다. 이름은 texts의 화면 이름이다.
    Array<nodegraph::GraphPinEnumEntry> entries;
};

} // namespace rocks
