#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>

namespace rocks::material {

// 저장된 inputType 값이 아는 종류인지다.
ROCKS_MATERIALSCHEMA_API bool IsKnownFunctionInputType(int64 value) noexcept;

// 함수 입력 종류가 호출 노드에서 받는 핀 타입이다(UE
// UMaterialExpressionFunctionInput::GetMaterialTypeFromInputType). 모르는 종류면 Any다.
//
// 사용 예:
//   FunctionInputPinType(FunctionInputType::Vector3); // MaterialPinType::Float3
ROCKS_MATERIALSCHEMA_API MaterialPinType FunctionInputPinType(FunctionInputType type) noexcept;

} // namespace rocks::material
