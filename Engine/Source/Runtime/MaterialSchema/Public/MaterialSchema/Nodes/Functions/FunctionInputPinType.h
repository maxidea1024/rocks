#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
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

// type인 핀과 이을 함수 입력의 종류다(UE FMaterialGraphSchemaAction_NewNode::SetFunctionInputType).
// 폭이 정해지지 않은 수는 Scalar이고, 어느 텍스처나 받는 핀은 Texture2D다. 함수 입력이 될 수 없는
// 종류(가상 텍스처, 행렬 등)면 비었다.
//
// 사용 예:
//   FunctionInputTypeForPin(MaterialPinType::Float2); // FunctionInputType::Vector2
ROCKS_MATERIALSCHEMA_API Optional<FunctionInputType>
FunctionInputTypeForPin(MaterialPinType type) noexcept;

// 함수 입력 종류의 표시 이름이다(UE UMaterialExpressionFunctionInput::GetInputTypeDisplayName —
// 이름은 데이터라 번역하지 않는다). LayerStack의 입력 핀 이름에 붙는다. 모르는 종류면
// "Unknown"이다.
//
// 사용 예:
//   FunctionInputTypeDisplayName(FunctionInputType::Vector3); // "Vector3"
ROCKS_MATERIALSCHEMA_API StringView FunctionInputTypeDisplayName(FunctionInputType type) noexcept;

} // namespace rocks::material
