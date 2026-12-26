#pragma once

#include <Base/Guid.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

// 머티리얼 속성 집합의 설정된 칸 하나다(속성 Guid → IR 값 — Docs/Design/MaterialSystem 6.12절).
// 설정되지 않은 칸은 목록에 없고, 읽는 쪽이 속성의 기본값을 쓴다
// (MaterialLoweringContext::AttributeValue).
struct MaterialAttributeEntry {
    // MaterialAttributeDefinition::id다.
    Guid id;
    IrValueId value = NoIrValue;
};

} // namespace rocks::material
