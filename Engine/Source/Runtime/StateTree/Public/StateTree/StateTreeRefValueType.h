#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 매개변수에 든 ref가 가리킬 값의 종류다(UE EStateTreePropertyRefType — Docs/Design/StateTree
// 8.7절). PropertyBagPropertyType과 같은 목록이고 저장하므로 순서를 바꾸지 않는다.
ROCKS_ENUM()
enum class StateTreeRefValueType : uint8 {
    None,
    Bool,
    UInt8,
    Int8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float32,
    Float64,
    Name,
    String,
    Text,
    // typeId = enum ID.
    Enum,
    // typeId = struct ID.
    Struct,
    // 실행 중 객체 weak 참조다. typeId = 대상 클래스 ID.
    Object,
    // 에셋 soft 참조다. typeId = 대상 클래스 ID.
    SoftObject,
    // typeId = Base 클래스 ID.
    Class
};

} // namespace rocks
