#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <ToolElements/Filtering/TextFilterMode.h>
#include <ToolElements/Filtering/TextFilterTarget.h>

namespace rocks::ui {

// 검색 상자 글자를 해석한 필터 식이다(Docs/Design/UiToolkit 41.1절 — UE
// FTextFilterExpressionEvaluator). 한 번 해석해 두고 항목마다 Matches로 평가한다.
//
// 문법(UE와 같다 — 다른 점은 41.5절):
// - 낱말을 나란히 두면 AND다. 연산자는 대문자 `AND`·`&&`·`&`, `OR`·`||`·`|`, `NOT`·`!`이고
//   (`AND`·`OR`·`NOT`은 뒤에 공백이나 `(`가 올 때만 연산자), 괄호로 묶는다. 우선순위는 NOT > AND
//   > OR다.
// - 낱말 글자: 기본은 포함(Partial), 앞 `+`는 같음(Exact), 앞 `...`은 EndsWith, 뒤 `...`은
//   StartsWith, 그다음 앞 `-`는 결과 뒤집기다. `"…"`·`'…'`는 공백·연산자를 담는 한 낱말이고
//   안에서 `\"`·`\\`는 글자다. 홑따옴표는 글자(영숫자·비ASCII) 바로 뒤가 아닐 때만 구를
//   연다(Player's는 글자).
// - Complex 방식: `키 연산 값`(`=`·`==`·`:`, `!=`·`!:`, `<`, `<=`·`<:`, `>`, `>=`·`>:`)은 키
//   비교다. `-12.5`처럼 낱말 전체가 수면 부호를 뒤집기로 읽지 않는다.
// - 함수: AddFunction으로 등록한 이름 바로 뒤의 `(…)`는 그 함수 호출이고 괄호 안 글자를 넘긴다.
// - 연산자만 있고 글자 낱말이 없으면(예: "OR") 식 전체를 글자 하나로 찾는다(UE).
// - 빈 식(공백뿐)은 모든 항목이 맞는다. 해석에 실패한 식은 어떤 항목도 맞지 않는다(UE).
//
// 사용 예:
//   TextFilterExpression filter(allocator);
//   if (auto parsed = filter.Parse(search.GetText()); !parsed) {
//       // filter.ErrorPosition()이 문제 자리(byte)다 — 상자에 오류를 보인다.
//   }
//   for (const Asset& asset : assets) {
//       if (filter.Matches(AssetTarget(asset))) { ... }
//   }
//
// 수명: allocator는 이 객체보다 오래 산다. 함수 delegate는 Matches 동안 불린다.
class ROCKS_TOOLELEMENTS_API TextFilterExpression {
public:
    using Function = Delegate<bool(StringView)>;

    explicit TextFilterExpression(Allocator& allocator,
                                  TextFilterMode mode = TextFilterMode::Complex) noexcept;

    // text를 해석해 앞 식을 바꾼다.
    // - 닫히지 않은 따옴표, 짝 없는 괄호, 빈 괄호, 피연산자 없는 연산자(`OR`로 시작, `a OR OR b`,
    //   뒤에 공백이 있는 끝의 `OR `·`NOT ` — 공백 없는 끝의 `OR`·`NOT`은 글자다), 키나 값 없는
    //   비교(`=mesh`·`type=`), 너무 깊은 괄호·NOT(TextFilterMaxDepth)은 InvalidArgument이고
    //   ErrorPosition이 그 자리(byte)다.
    // - 할당 실패는 그 오류다.
    // - 실패하면 식은 실패 상태다(Matches는 모두 거짓, IsValid 거짓).
    Result<void> Parse(StringView text) noexcept;
    // 해석된 식이 비었는가다(빈 식은 모두 맞는다).
    bool IsEmpty() const noexcept;
    // 마지막 Parse가 성공했는가다.
    bool IsValid() const noexcept;
    // 키 비교가 있는가다(UE ETextFilterExpressionType::Complex).
    bool IsComplex() const noexcept;
    usize ErrorPosition() const noexcept;
    // 함수 이름을 등록한다(대소문자 무시). Parse 전에 부른다. 빈 이름·빈 delegate는
    // InvalidArgument, 같은 이름은 AlreadyExists다.
    Result<void> AddFunction(StringView name, Function&& function) noexcept;
    bool Matches(const TextFilterTarget& target) const noexcept;

private:
    struct Text {
        explicit Text(Allocator& allocator) noexcept : value(allocator) {
        }

        String value;
        TextFilterTextMode mode = TextFilterTextMode::Partial;
        bool invert = false;
    };

    enum class NodeKind : uint8 {
        Text,
        Compare,
        Call,
        Not,
        And,
        Or
    };
    struct Node {
        NodeKind kind = NodeKind::Text;
        TextFilterComparison comparison = TextFilterComparison::Equal;
        // Text: a = 글자. Compare: a = 키, b = 값. Call: a = 함수, b = 인자 글자. Not: a = 자식.
        // And·Or: links_[a, a + b)가 자식이다(긴 낱말 줄도 재귀 깊이가 늘지 않는다).
        uint32 a = 0;
        uint32 b = 0;
    };

    struct NamedFunction {
        explicit NamedFunction(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        Function function;
    };

    struct Parser;
    bool Evaluate(uint32 node, const TextFilterTarget& target) const noexcept;

    Allocator& allocator_;
    TextFilterMode mode_;
    Array<Text> texts_;
    Array<Node> nodes_;
    Array<uint32> links_;
    Array<NamedFunction> functions_;
    uint32 root_ = 0;
    usize errorPosition_ = 0;
    bool empty_ = true;
    bool valid_ = true;
    bool complex_ = false;
};

// 괄호·NOT 중첩 한도다(평가가 재귀이므로 깊은 식을 거부한다).
inline constexpr uint32 TextFilterMaxDepth = 64;

} // namespace rocks::ui
