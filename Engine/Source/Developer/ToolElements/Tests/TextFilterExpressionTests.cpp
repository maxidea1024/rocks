#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Filtering/TextFilterCompare.h>
#include <ToolElements/Filtering/TextFilterExpression.h>

// 필터 식 시험이다(Docs/Design/UiToolkit 41.1절 — UE FTextFilterExpressionEvaluator 문법):
// 나란한 AND·연산자 별칭·우선순위·괄호·NOT, 글자 변형(+ ... -)·따옴표 구·이스케이프, 키 비교와 수
// 비교, Basic 방식, 함수, 연산자만 있는 식, 유니코드 공백, 해석 오류 자리와 실패 상태.
namespace rocks::ui {

namespace {

// 이름과 Type·Size 키를 가진 견본 항목이다.
class FilterSample final : public TextFilterTarget {
public:
    FilterSample(StringView name, StringView type, StringView size) noexcept
        : name_(name), type_(type), size_(size) {
    }

    bool TestText(StringView value, TextFilterTextMode mode) const noexcept override {
        return TextFilterCompareText(name_, value, mode);
    }

    bool TestKey(StringView key, StringView value, TextFilterComparison comparison,
                 TextFilterTextMode mode) const noexcept override {
        if (EqualsIgnoringAsciiCase(key, "Type")) {
            return TextFilterCompareValue(type_, value, comparison, mode);
        }

        if (EqualsIgnoringAsciiCase(key, "Size")) {
            return TextFilterCompareValue(size_, value, comparison, mode);
        }

        return false;
    }

private:
    StringView name_;
    StringView type_;
    StringView size_;
};

struct FilterSamples {
    FilterSample rock{"SM_Rock_Large", "StaticMesh", "2048"};
    FilterSample tree{"SM_Tree", "StaticMesh", "512"};
    FilterSample hit{"S_Rock_Hit", "Sound", "96"};
    FilterSample spaced{"Rock Wall Big", "Blueprint", "64"};
};

} // namespace

TEST(ToolElements_TextFilterExpressionEvaluatesBooleanGrammar) {
    SystemAllocator allocator;
    TextFilterExpression filter(allocator);
    const FilterSamples s;
    // 빈 식(공백·전각 공백·NBSP)은 모두 통과한다.
    REQUIRE(filter.Parse(" \xE3\x80\x80\xC2\xA0 "));
    CHECK(filter.IsEmpty() && filter.IsValid() && filter.Matches(s.rock));
    // 나란한 낱말은 AND(대소문자 무시) — 전각 공백도 나눈다.
    REQUIRE(filter.Parse("rock\xE3\x80\x80LARGE"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit) && !filter.Matches(s.tree));
    // 연산자 별칭: AND·&&·&, OR·||·|, NOT·!.
    for (const StringView text : {"rock AND hit", "rock && hit", "rock&hit"}) {
        REQUIRE(filter.Parse(text));
        CHECK(filter.Matches(s.hit) && !filter.Matches(s.rock));
    }

    for (const StringView text : {"tree OR hit", "tree || hit", "tree|hit"}) {
        REQUIRE(filter.Parse(text));
        CHECK(filter.Matches(s.tree) && filter.Matches(s.hit) && !filter.Matches(s.rock));
    }

    for (const StringView text : {"rock NOT hit", "rock !hit", "rock -hit"}) {
        REQUIRE(filter.Parse(text));
        CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit));
    }

    // 소문자 or는 연산자가 아니라 글자다(UE — 연산자는 대문자).
    REQUIRE(filter.Parse("tree or"));
    CHECK(!filter.Matches(s.tree));
    // 끝의 OR(뒤 공백 없음)도 글자다.
    REQUIRE(filter.Parse("Rock_Hit OR"));
    CHECK(!filter.Matches(s.hit));
    // NOT > AND > OR: (tree) OR (rock AND hit), 괄호로 바꾼다.
    REQUIRE(filter.Parse("tree OR rock hit"));
    CHECK(filter.Matches(s.tree) && filter.Matches(s.hit) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("(tree OR rock) hit"));
    CHECK(!filter.Matches(s.tree) && filter.Matches(s.hit));
    REQUIRE(filter.Parse("NOT (tree OR hit)"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.tree));
    REQUIRE(filter.Parse("NOT(tree)"));
    CHECK(!filter.Matches(s.tree) && filter.Matches(s.rock));
    // OR 셋 이상.
    REQUIRE(filter.Parse("tree OR hit OR wall"));
    CHECK(filter.Matches(s.tree) && filter.Matches(s.hit) && filter.Matches(s.spaced) &&
          !filter.Matches(s.rock));
    // 연산자만 있으면 식 전체가 글자다(UE): "OR"을 이름에서 찾는다.
    REQUIRE(filter.Parse("OR"));
    CHECK(filter.IsValid() && !filter.Matches(s.rock));
    // 연산자 뒤 전각 공백도 떼고 글자로 찾는다("OR" — Door).
    const FilterSample door{"Door", "Blueprint", "1"};
    REQUIRE(filter.Parse("OR\xE3\x80\x80"));
    CHECK(filter.Matches(door) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("\xC2\xA0OR\xC2\xA0"));
    CHECK(filter.Matches(door));
    // 긴 낱말 줄도 재귀 깊이와 상관없다.
    String many(allocator);
    for (int i = 0; i < 200; ++i) {
        REQUIRE(many.TryAppend("large "));
    }

    REQUIRE(filter.Parse(many.View()));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit));
}

TEST(ToolElements_TextFilterExpressionReadsTextModesAndQuotes) {
    SystemAllocator allocator;
    TextFilterExpression filter(allocator);
    const FilterSamples s;
    // + 같음, ...앞 EndsWith, 뒤... StartsWith.
    REQUIRE(filter.Parse("+sm_tree"));
    CHECK(filter.Matches(s.tree) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("...large"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.tree));
    REQUIRE(filter.Parse("s_rock..."));
    CHECK(filter.Matches(s.hit) && !filter.Matches(s.rock));
    // 공백이 든 따옴표 구는 한 낱말이고 포함 비교다(UE — 따옴표는 Exact가 아니다).
    REQUIRE(filter.Parse("\"wall big\""));
    CHECK(filter.Matches(s.spaced) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("'Rock Wall'"));
    CHECK(filter.Matches(s.spaced));
    // 따옴표 구 NOT, 같음 + 따옴표.
    REQUIRE(filter.Parse("rock -\"wall big\""));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.spaced));
    REQUIRE(filter.Parse("+\"rock wall big\""));
    CHECK(filter.Matches(s.spaced));
    // 낱말 안 따옴표는 글자로 남는다(UE ConsumeTextImpl): ab"c d"는 `ab"c d"`를 찾는다.
    REQUIRE(filter.Parse("rock\"_l\""));
    CHECK(!filter.Matches(s.rock));
    // 아포스트로피(글자 뒤 홑따옴표)는 글자이고, 낱말 앞·- 뒤 홑따옴표는 구를 연다.
    const FilterSample player{"Player's Car", "Blueprint", "1"};
    REQUIRE(filter.Parse("player's"));
    CHECK(filter.IsValid() && filter.Matches(player) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("car -'rock wall'"));
    CHECK(filter.Matches(player));
    REQUIRE(filter.Parse("wall -'rock wall'"));
    CHECK(!filter.Matches(s.spaced));
    // 이스케이프: \" 는 따옴표 글자다.
    const FilterSample quoted{"Say \"Hi\"", "Sound", "1"};
    REQUIRE(filter.Parse("\"say \\\"hi\""));
    CHECK(filter.Matches(quoted));
    // 빈 따옴표는 빈 포함(모두 맞음), 끝의 빈 NOT(-)은 빈 글자 뒤집기(모두 아님), --x는 "-x"
    // 뒤집기.
    REQUIRE(filter.Parse("\"\""));
    CHECK(filter.Matches(s.rock));
    REQUIRE(filter.Parse("rock -"));
    CHECK(!filter.Matches(s.rock));
    const FilterSample dashed{"Rock-Hit", "Sound", "1"};
    REQUIRE(filter.Parse("rock --hit"));
    CHECK(filter.Matches(s.hit) && !filter.Matches(dashed));
}

TEST(ToolElements_TextFilterExpressionComparesKeysNumbersAndFunctions) {
    SystemAllocator allocator;
    TextFilterExpression filter(allocator);
    const FilterSamples s;
    // 같음 별칭 = == :, 다름 != !:. 따옴표 없는 값은 포함이다(UE Partial).
    for (const StringView text : {"type=mesh", "Type==mesh", "type:mesh"}) {
        REQUIRE(filter.Parse(text));
        CHECK(filter.IsComplex() && filter.Matches(s.rock) && !filter.Matches(s.hit));
    }

    for (const StringView text : {"type!=mesh", "type!:mesh"}) {
        REQUIRE(filter.Parse(text));
        CHECK(!filter.Matches(s.rock) && filter.Matches(s.hit));
    }

    // + 값은 같음, 따옴표 값의 공백, 값 앞 -는 뒤집기, NOT은 비교 전체에 붙는다.
    REQUIRE(filter.Parse("type=+mesh"));
    CHECK(!filter.Matches(s.rock));
    REQUIRE(filter.Parse("type=\"static mesh\""));
    CHECK(!filter.Matches(s.rock));
    REQUIRE(filter.Parse("type=-sound"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit));
    REQUIRE(filter.Parse("NOT type=sound"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit));
    // 키 앞 -도 비교를 뒤집는다(Rocks — UE는 키의 -를 버린다).
    REQUIRE(filter.Parse("-type!=sound"));
    CHECK(!filter.Matches(s.rock) && filter.Matches(s.hit));
    // 수 비교 < <= <: > >= >:, 글자 크기 비교는 거짓이다.
    REQUIRE(filter.Parse("size>1000"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.tree));
    REQUIRE(filter.Parse("size<=512"));
    CHECK(filter.Matches(s.tree) && filter.Matches(s.hit) && !filter.Matches(s.rock));
    REQUIRE(filter.Parse("size<:96 OR size>:2048"));
    CHECK(filter.Matches(s.hit) && filter.Matches(s.rock) && !filter.Matches(s.tree));
    REQUIRE(filter.Parse("size<100.5"));
    CHECK(filter.Matches(s.hit));
    REQUIRE(filter.Parse("type<sound"));
    CHECK(!filter.Matches(s.rock) && !filter.Matches(s.hit));
    // 모르는 키는 거짓이고 NOT은 뒤집는다(UE).
    REQUIRE(filter.Parse("color=red"));
    CHECK(!filter.Matches(s.rock));
    REQUIRE(filter.Parse("NOT color=red"));
    CHECK(filter.Matches(s.rock));
    // Complex의 수 낱말은 부호를 뒤집기로 읽지 않는다.
    const FilterSample negative{"Offset -5", "Sound", "1"};
    REQUIRE(filter.Parse("-5"));
    CHECK(filter.Matches(negative));
    // Basic 방식은 비교 기호가 글자다.
    TextFilterExpression basic(allocator, TextFilterMode::Basic);
    const FilterSample equation{"a=b", "Sound", "1"};
    REQUIRE(basic.Parse("a=b"));
    CHECK(!basic.IsComplex() && basic.Matches(equation) && !basic.Matches(s.rock));
    // 함수: 등록한 이름 바로 뒤 괄호, 인자는 괄호 안 글자다. 이름 뒤 공백이면 묶음이다.
    StringView seen;
    REQUIRE(filter.AddFunction(
        "Path", TextFilterExpression::Function::CreateLambda([&seen](StringView argument) noexcept {
            seen = argument;
            return argument == "/Game/Maps";
        })));
    CHECK(filter
              .AddFunction("path", TextFilterExpression::Function::CreateLambda(
                                       [](StringView) noexcept { return true; }))
              .Error() == ErrorCode::AlreadyExists);
    CHECK(filter.AddFunction({}, TextFilterExpression::Function{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(filter.Parse("path( /Game/Maps ) rock"));
    CHECK(filter.Matches(s.rock) && seen == "/Game/Maps" && !filter.Matches(s.tree));
    REQUIRE(filter.Parse("rock (large)"));
    CHECK(filter.Matches(s.rock) && !filter.Matches(s.hit));
}

TEST(ToolElements_TextFilterExpressionReportsErrorPositions) {
    SystemAllocator allocator;
    TextFilterExpression filter(allocator);
    const FilterSamples s;
    struct Case {
        StringView text;
        usize position;
    };
    // 닫히지 않은 따옴표·OR로 시작·OR 연속·끝의 연산자·키 없는 비교·값 없는 비교·짝 없는 괄호·빈
    // 괄호·끝의 NOT·비교 연속. 자리는 byte다(한글 3 byte).
    const Case cases[] = {
        {"rock \"open", 5}, {"OR rock", 0},   {"a OR OR b", 5}, {"a ||", 2},
        {"=mesh", 0},       {"type=", 4},     {"(rock", 0},     {"rock)", 4},
        {"rock ()", 5},     {"rock NOT ", 5}, {"a=b=c", 3},     {"바위 'x", 7},
    };
    for (const Case& item : cases) {
        auto parsed = filter.Parse(item.text);
        CHECK(!parsed && parsed.Error() == ErrorCode::InvalidArgument);
        CHECK(filter.ErrorPosition() == item.position);
        // 실패한 식은 아무것도 맞지 않는다(UE TestTextFilter).
        CHECK(!filter.IsValid() && !filter.IsEmpty() && !filter.Matches(s.rock));
    }

    // 괄호 깊이 한도.
    String deep(allocator);
    for (uint32 i = 0; i <= TextFilterMaxDepth + 1; ++i) {
        REQUIRE(deep.TryAppend("("));
    }

    REQUIRE(deep.TryAppend("rock"));
    for (uint32 i = 0; i <= TextFilterMaxDepth + 1; ++i) {
        REQUIRE(deep.TryAppend(")"));
    }

    CHECK(filter.Parse(deep.View()).Error() == ErrorCode::InvalidArgument);
    // 고친 식은 다시 맞는다.
    REQUIRE(filter.Parse("rock"));
    CHECK(filter.IsValid() && filter.Matches(s.rock));
}

} // namespace rocks::ui
