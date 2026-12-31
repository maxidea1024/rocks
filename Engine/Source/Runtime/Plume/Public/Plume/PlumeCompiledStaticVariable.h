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
// - scriptsDiffer: 시스템 생성·갱신 스크립트가 다른 값(또는 타입)을 썼다(value는 갱신 값 —
//   컴파일 Warning StaticVariableScriptsDiffer와 같은 판정, 10.19-Pu6dMaterialContract.ko.md
//   10.19.4.3절 PUD446). 메시지가 없는 실행·쿠킹 경로가 충돌을 안다.
//
// 사용 예:
//   if (const PlumeCompiledStaticVariable* found =
//           PlumeFindCompiledStaticVariable(data, "System.Quality")) {
//       if (found->type == PlumeTypes::Int) { /* found->value */ }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

// 형식 구역 StaticVariables 기록 표지의 scriptsDiffer bit다(형식 판 11).
inline constexpr uint32 PlumeStaticVariableScriptsDifferFlag = 1u;

struct PlumeCompiledStaticVariable {
    explicit PlumeCompiledStaticVariable(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    int32 value = 0;
    bool scriptsDiffer = false;
};

} // namespace rocks
