#pragma once

#include "BakeMaterialStatus.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 머티리얼 IR 연산 테이블이다(Docs/Design/Ignis 14.9.2절 "연산 테이블" — BakeMaterialOperations).
// 연산 99개마다 굽기 상태를 둔다(IG4a2가 평가 함수를 더한다). Custom HLSL 셋만 미지원이고
// Pending·SurfaceRef·AttributesRef·AggregateRef는 계약 위반, 나머지는 정확이다. 미분 둘은 정점
// 평가일 때만 근사다(상태 검사가 평가 방식을 보고 정한다 — 여기서는 정확).
namespace rocks::bake_material {

// op의 상태다. 범위 밖 번호는 Contract다.
BakeMaterialStatus OperationStatus(material::IrOp op) noexcept;

} // namespace rocks::bake_material
