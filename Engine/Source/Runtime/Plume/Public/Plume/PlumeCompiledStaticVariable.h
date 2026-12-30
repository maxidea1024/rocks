#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 읽은 시스템 컴파일 결과(PlumeCompiledSystemData)의 static 변수 값 하나다(Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2절 — 형식 구역 StaticVariables, UE
// StaticVariablesWritten). 시스템 생성·갱신 스크립트가 System.·풀린 이미터 이름에 static 타입
// 쓰기로 쓴 값이다. 쿠킹·편집기가 Mesh LOD binding 값을 채울 때 읽는다(실행은 쓰지 않는다).
// - name: 변수 이름(예 "MyEmitter.LodLevel").
// - type: 값 타입(int·bool·enum — int32 성분 하나).
// - value: 6.12.5절 static 값(bool은 0·1).
//
// 사용 예:
//   if (const PlumeCompiledStaticVariable* found =
//           PlumeFindCompiledStaticVariable(data, "System.Quality")) {
//       if (found->type == PlumeTypes::Int) { /* found->value */ }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeCompiledStaticVariable {
    explicit PlumeCompiledStaticVariable(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    int32 value = 0;
};

} // namespace rocks
