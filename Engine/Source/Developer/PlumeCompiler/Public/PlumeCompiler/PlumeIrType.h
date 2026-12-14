#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// Plume IR 값의 형이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 값 하나는 행마다
// 32 bit lane 하나다. half는 저장 형이라 IR에 없다(입출력 명령이 float로 바꾼다).
namespace rocks {

enum class PlumeIrType : uint8 {
    // IEEE binary32.
    Float,
    // 2의 보수 int32.
    Int,
    // mask: 참은 모든 bit(0xFFFFFFFF), 거짓은 0(7.12절).
    Bool
};

// IR 글에 쓰는 형 이름("float"·"int"·"bool")이다.
ROCKS_PLUMECOMPILER_API StringView PlumeIrTypeName(PlumeIrType type) noexcept;

} // namespace rocks
