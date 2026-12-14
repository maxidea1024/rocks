#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeIrType.h>

// IR 스크립트의 외부 함수(포트 함수) 선언 보기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.12.1절, 7.5절). portSlot·name은 실행 때 결합 열쇠, flags는 PlumeVmExternalRequiresSerial
// 등이다. name·inputs·outputs는 그 스크립트가 살아 있는 동안 유효하다.
//
// 사용 예:
//   const PlumeIrExternal external = script.External(0);
//   const usize arity = external.inputs.Size();
namespace rocks {

struct PlumeIrExternal {
    uint16 portSlot = 0;
    StringView name;
    Span<const PlumeIrType> inputs;
    Span<const PlumeIrType> outputs;
    uint8 flags = 0;
};

} // namespace rocks
