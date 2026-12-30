#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeUniformSource.h>

// 읽은 컴파일 결과의 uniform 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3 ParameterLayouts 구역). 실행 전에 uniform slot
// [firstSlot, firstSlot + slotCount)를 source가 가리키는 값으로 채운다.
// - slotCount: 타입의 float·int32·half 성분 수다.
// - source: 값 근원이다(index 뜻은 PlumeUniformSource — 읽은 데이터에서 User는 userNames 번호).
//
// 사용 예:
//   for (const PlumeCompiledUniformData& uniform : script.uniforms) {
//       Fill(uniform.source, uniforms.Subspan(uniform.firstSlot, uniform.slotCount));
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeCompiledUniformData {
    explicit PlumeCompiledUniformData(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    uint32 firstSlot = 0;
    uint32 slotCount = 0;
    PlumeUniformSource source;
};

} // namespace rocks
