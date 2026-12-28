#pragma once

#include "BakeMaterialEvalContext.h"
#include "BakeMaterialStatus.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 머티리얼 IR 연산 테이블이다(Docs/Design/Ignis 14.9.2절 "연산 테이블" — BakeMaterialOperations).
// 연산 99개마다 굽기 상태와 평가 함수를 둔다(IG4a2a — 미분·보간 등은 IG4a2b가 채운다). Custom HLSL
// 셋만 미지원이고 SurfaceRef·AttributesRef·AggregateRef·WorldPositionTile은 계약 위반(모듈에 남지
// 않음 — 개정 32), 나머지는 정확이다(Pending은 형별 0이고 고른 칸 진단은 평가기 몫). 미분 둘은 정점
// 평가일 때만 근사다(상태 검사가 평가 방식을 보고 정한다 — 여기서는 정확).
namespace rocks::bake_material {

// op의 상태다. 범위 밖 번호는 Contract다.
ROCKS_IGNIS_API BakeMaterialStatus OperationStatus(material::IrOp op) noexcept;

// op의 평가 함수다(BakeMaterialEvalFunctions.h). 아직 없는 칸·Custom 셋·범위 밖 번호는 null이다.
ROCKS_IGNIS_API BakeMaterialEvalFunction OperationEvalFunction(material::IrOp op) noexcept;

} // namespace rocks::bake_material
