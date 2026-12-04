#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <MaterialCompiler/MaterialFunctionParameterOverride.h>

// 함수 인스턴스 override 조회 결과다(Docs/Design/MaterialSystem 12.9절 MS6c 2항 —
// Translator::FindFunctionOverride).
namespace rocks::material::detail {

struct FunctionOverrideHit {
    // 찾은 표 항목이다(없으면 null).
    const MaterialFunctionParameterOverride* entry = nullptr;
    // override를 준 함수 인스턴스 AssetId 값과 그 호출부터 노드까지의 호출 수다.
    Guid function;
    uint32 calls = 0;
};

} // namespace rocks::material::detail
