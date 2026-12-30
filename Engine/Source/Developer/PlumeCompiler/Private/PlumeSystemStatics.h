#pragma once

#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>

// 시스템 합성의 static 변수 합치기다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.2절). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// result.staticVariables를 시스템 생성 → 시스템 갱신의 staticVariablesWritten으로 채운다(System.·
// 풀린 이미터 이름만 — 입자 단계 Particles. 기록은 이미터마다 데이터셋이 따로라 합치지 않는다).
// 두 스크립트가 같은 이름에 다른 타입·값을 기록하면 갱신 기록을 두고(UE ForEachScript의 나중
// 스크립트) Warning StaticVariableScriptsDiffer(role SystemUpdate, subject 이름)를 result.messages
// 끝에 더한다(PUD239). 이름은 글 사본이고(형식 쓰기가 pool 없이 쓴다) 같은 이름은 NameTextEquals
// 비교다. 차례는 이름 글의 ASCII 대소문자 무시 순이다. 오류: OutOfMemory·이름 pool 조회 실패.
Result<void> PlumeComposeStaticVariables(NamePool& names, PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
