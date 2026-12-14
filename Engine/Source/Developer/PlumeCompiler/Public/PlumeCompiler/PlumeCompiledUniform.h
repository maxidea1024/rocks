#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 컴파일한 스크립트의 호출자 상수 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절
// 결과 uniforms). 실행 때 호출자가 uniform slot [firstSlot, firstSlot + slotCount)에 값을 성분
// 순서(float → int32 → half, half는 float bit)로 채운다. bool 성분은 −1·0이다. name은 매개변수
// 이름 원문이다(엔진 상수 기본값처럼 문서 pool에 없는 이름도 있다 — 같은 이름 비교는
// NameTextEquals).
//
// 사용 예:
//   for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
//       FillSlots(uniform.name.View(), uniform.firstSlot, uniform.slotCount);
//   }
namespace rocks {

struct PlumeCompiledUniform {
    explicit PlumeCompiledUniform(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    uint32 firstSlot = 0;
    uint32 slotCount = 0;
};

} // namespace rocks
