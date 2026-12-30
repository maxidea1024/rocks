#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

inline constexpr uint32 ExchangeRigNoFormula = NumericLimits<uint32>::Max();

enum class ExchangeRigFormulaKind : uint8 {
    // JSON 값이다. 열거형의 핀에 놓는 글은 열거자의 이름이다. 예: 1.0, true, "XYZ", {"X":0}
    Literal,
    // UE 핀의 자리나 앞에서 만든 노드의 출력이다. 예: Space, Parents.Weight, turn.Axis.X
    Path,
    // 상수로 바로 계산하거나 읽는 때에 계산하는 함수다. 예: axis(Axis)
    Function,
    // 새 Rocks 노드다. 예: Rig.Math.Add(A, B)
    Node
};

// 표에 적은 식의 마디 하나다. 글은 표를 가리킨다.
struct ExchangeRigFormula {
    ExchangeRigFormulaKind kind = ExchangeRigFormulaKind::Literal;
    // Literal은 JSON, Path는 자리, Function과 Node는 이름이다.
    StringView text;
    // 인자나 속성으로 적힌 이름이다. 없으면 비어 있고 차례로 정한다.
    StringView name;
    bool isProperty = false;
    // "핀?: 식": 속성에 따라 없는 핀이면 놓지 않는다.
    bool isOptional = false;
    // 첫 인자와 다음 형제다. 속성이 인자의 앞에 온다. 없으면 ExchangeRigNoFormula다.
    uint32 first = ExchangeRigNoFormula;
    uint32 next = ExchangeRigNoFormula;
};

// 식 text를 읽어 마디들을 out 뒤에 더하고 뿌리의 번호를 준다(Docs/Design/UnrealExchange 28.8절).
//
//   Rig.Math.Random{type: "Vec3"}(Seed, Minimum: Rig.Math.Negate(Range))
//   enum(Type, Plane, Cylinder=Tube)     // 이름이 다르면 UE의 이름을 앞에 적는다
//
// 노드의 '{' 안은 속성, '(' 안은 핀이다. "핀?: 식"은 속성에 따라 없을 수 있는 핀이다. 이름이 없는
// 핀은 Rocks 노드의 값 입력에 차례로 놓인다. 오류: 문법에 맞지 않으면 InvalidArgument, 할당 실패.
Result<uint32> ReadExchangeRigFormula(StringView text, Array<ExchangeRigFormula>& out) noexcept;

} // namespace rocks::exchange_detail
