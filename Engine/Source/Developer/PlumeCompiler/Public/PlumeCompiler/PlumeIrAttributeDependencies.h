#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeCompiler/PlumeIrScript.h>

// 속성 다듬기 판정이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2b
// — UE FNiagaraAttributeTrimmer 공격 모드를 IR 의존으로). kept는 layout 변수 순서의 표지(0·1)이고
// 씨앗(남길 속성)을 넣어 부른다. 스크립트마다 시작 명령 — 남길 속성 열의 Output(데이터셋 0),
// 데이터셋 0이 아닌 Output, AcquireIndex, UpdateId, 순수 표지(PlumeVmExternalPure) 없는
// ExternalCall — 에서 피연산자를 거꾸로 따라가 닿은 데이터셋 0 Input의 속성을 kept에 더한다. 새로
// 더한 속성이 없을 때까지 모든 스크립트를 되풀이한다(생성 쓰기 → 갱신 읽기 → 다른 속성).
//
// 사용 예:
//   Array<uint8> kept(allocator);   // layout.VariableCount()개, 씨앗은 1
//   const PlumeIrScript* scripts[] = {&spawn.ir, &update.ir};
//   if (auto marked = MarkPlumeIrAttributeDependencies(scripts, layout, kept.View()); !marked) {}
//
// 인자: scripts의 데이터셋 0 열은 layout과 같은 배치여야 한다. 오류: InvalidArgument(kept 크기가
// 변수 수와 다름, 데이터셋 0 Input·Output 성분이 layout 열 밖), OutOfMemory. 실패하면 kept는
// 일부만 늘었을 수 있다. 스레드: 인자만 읽고 쓴다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void>
MarkPlumeIrAttributeDependencies(Span<const PlumeIrScript* const> scripts,
                                 const PlumeDataSetLayout& layout, Span<uint8> kept) noexcept;

} // namespace rocks
