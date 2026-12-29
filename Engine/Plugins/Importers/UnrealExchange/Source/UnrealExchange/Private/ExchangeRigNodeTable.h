#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// UE 노드의 대응을 적은 글이다(Docs/Design/UnrealExchange 27.8절). 글은 정적이다.
//
//   MathFloatAdd MathDoubleAdd
//     Result -> Rig.Math.Add(A, B)
//   SetTranslation
//     Rig.SetTranslation(Item, space(Space), bInitial, Value, Weight,
//       bPropagateToChildren)
//
// 들여쓰지 않은 줄은 UE 노드의 이름들이고, 들여쓴 줄이 그 노드들의 대응이다. 들여쓰기는 한 단계에
// 두 칸이다. ','나 여는 괄호로 끝나는 줄은 다음 줄로 이어진다. '#'으로 시작하는 줄은 주석이다. 식의
// 문법은 ExchangeRigFormula.h에 있다.
struct ExchangeRigTableText {
    // 이름의 앞에 붙는 글이다. '_'로 끝난다. 예: "RigVMFunction_"
    StringView prefix;
    StringView text;
};

enum class ExchangeRigTableLineKind : uint8 {
    // "이름 = 노드{속성: 식}(식, 핀: 식)"이나 이름이 없는 "노드(…)". 실행 노드면 적힌 차례로 돈다.
    // 이름이 없는 식은 이름으로 주지 않은 핀에 앞에서부터 놓인다.
    Make,
    // "UE핀 -> 식": UE 출력의 식이다.
    Give,
    // "drop UE핀 [unless 값 …]": 뜻을 알고 버린다. 적힌 값이 아니면 경고한다.
    Drop,
    // "when 설정 is 값 [값 …]": 설정은 UE 핀의 자리나 함수다. 예: "when isNone(Space)
    // is true"
    When,
    // "each UE핀": 배열의 원소마다 되풀이한다.
    Each,
    // "differs 까닭": 옮기지만 결과가 UE와 다를 수 있다.
    Differs,
    // "none 까닭": 대응이 없다.
    None,
    // "skip": 자세와 상관없어 건너뛴다.
    Skip
};

struct ExchangeRigTableLine {
    ExchangeRigTableLineKind kind = ExchangeRigTableLineKind::Skip;
    // 0부터 센다. When과 Each의 아래는 하나 크다.
    uint32 level = 0;
    // Make는 Rocks 노드의 이름(없을 수 있다), Give·Drop·When·Each는 UE 핀의 자리다.
    StringView name;
    // Make와 Give는 식, Drop과 When은 값들, Differs와 None은 까닭이다. 식에는 줄바꿈이 있을 수
    // 있다.
    StringView text;
};

// 노드의 이름으로 찾는 표다. 다른 스레드와 나눠 쓰지 않는다.
class ExchangeRigNodeTable {
public:
    explicit ExchangeRigNodeTable(Allocator& allocator) noexcept : blocks_(allocator) {
    }

    ExchangeRigNodeTable(const ExchangeRigNodeTable&) = delete;
    ExchangeRigNodeTable& operator=(const ExchangeRigNodeTable&) = delete;

    // 표의 노드들을 찾을 수 있게 한다. 오류: 이름이 겹치면 AlreadyExists, 할당 실패.
    Result<void> Add(const ExchangeRigTableText& table) noexcept;

    // type의 대응이다. 앞의 "/Script/…."은 뗀 이름이다. 예: "RigUnit_AimItem". 없으면 비어 있다.
    StringView Find(StringView type) const noexcept;

    usize Size() const noexcept {
        return blocks_.Size();
    }

    // 대응 block의 줄들을 out에 더한다. 오류: 문법에 맞지 않으면 InvalidArgument, 할당 실패.
    static Result<void> Read(StringView block, Array<ExchangeRigTableLine>& out) noexcept;

private:
    struct Block {
        StringView prefix;
        StringView name;
        StringView text;
    };

    // 이름의 차례로 늘어서 있다.
    Array<Block> blocks_;
};

// 이 플러그인의 표를 모두 table에 더한다. 오류: 할당 실패.
Result<void> AddExchangeRigTables(ExchangeRigNodeTable& table) noexcept;

} // namespace rocks::exchange_detail
