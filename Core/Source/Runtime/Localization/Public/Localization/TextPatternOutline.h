#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/TextPattern.h>

namespace rocks {

// 서식 문구 하나의 구조다(Docs/Design/Localization 5.2절 "구조 꺼내기", LZ3c2a). 번역문 항목
// 검사(7.9절)가 원문과 번역문의 인자·값 자리·selector를 비교할 때 쓴다. Read가 문법을 검사하며
// 모은다(검사 모드 파서의 선택 hook — TextPattern.h).
//
// 수명: 목록의 StringView는 Read에 넘긴 문구를 빌린다(그 문구가 살아 있는 동안). 돌려주는 Span과
// 원소는 다음 Read 전까지 유효하다. 목록은 만든 때의 문구 allocator(TextAllocator — 시험의
// ScopedTextAllocatorOverride 안에서 만들면 그 allocator)에 둔다. override 범위 안에서 만든 객체는
// 그 범위 안에서 없앤다. 한 객체를 여러 스레드가 동시에 쓰지 않는다.
//
// 사용 예:
//   TextPatternOutline outline;
//   auto read = outline.Read("{Count, plural, one {# file} other {# files}}");
//   if (read && !read.Value().Failed()) {
//       for (const TextPatternOutline::Choice& choice : outline.Choices()) {
//           for (const TextPatternOutline::Selector& selector : outline.Selectors(choice)) { ... }
//       }
//   }
class ROCKS_LOCALIZATION_API TextPatternOutline {
public:
    // 인자 하나다(서로 다른 이름, 처음 나온 순). use는 모든 자리를 합친 요구 값이다(5.3절 — 같은
    // 이름의 Any와 Number는 Number).
    struct Argument {
        StringView name;
        TextArgumentUse use = TextArgumentUse::Any;
    };

    // 값 자리 하나다({Name}·number·josa — 문구에 나온 순). offset은 자리의 '{' byte 위치다.
    struct Value {
        StringView name;
        TextPatternValueStyle style = TextPatternValueStyle::Plain;
        usize offset = 0;
    };

    // 선택 인자 하나다(plural·selectordinal·select). 안쪽 선택 인자가 바깥보다 앞이다(닫는
    // 순서). offset은 자리의 '{' byte 위치다.
    struct Choice {
        StringView name;
        TextPatternChoice kind = TextPatternChoice::Select;
        usize offset = 0;
        usize firstSelector = 0;
        usize selectorCount = 0;
    };

    // selector 하나다(문구에 적힌 순). exact면 `=exactValue`, 아니면 keyword(plural 범주나 select
    // 값)다.
    struct Selector {
        StringView keyword;
        bool exact = false;
        uint64 exactValue = 0;
    };

    TextPatternOutline() noexcept;
    TextPatternOutline(const TextPatternOutline&) = delete;
    TextPatternOutline& operator=(const TextPatternOutline&) = delete;

    // pattern을 읽는다(앞 결과는 버린다). 문법 오류는 실패가 아니라 값이다 — 돌려준
    // TextPatternFailure가 Failed()면 목록은 비어 있다. 오류: 할당 실패 OutOfMemory(만든 때의
    // allocator가 실패를 돌려줄 때 — 기본 문구 allocator는 실패를 Fatal로 바꾼다). 실패하면 목록은
    // 비어 있다.
    Result<TextPatternFailure> Read(StringView pattern) noexcept;

    // 마지막 Read의 인자다(문법 오류·Read 전이면 비어 있다).
    Span<const Argument> Arguments() const noexcept;

    // 마지막 Read의 값 자리다(선택 인자 case 안의 것 포함, 문구에 나온 순).
    Span<const Value> Values() const noexcept;

    // 마지막 Read의 선택 인자다.
    Span<const Choice> Choices() const noexcept;

    // choice의 selector다. choice는 이 객체의 마지막 Choices()에서 온 것이어야 한다(아니면 범위
    // 밖이 Fatal이다).
    Span<const Selector> Selectors(const Choice& choice) const noexcept;

    // 이름이 name인 인자다. 없으면 nullptr다.
    const Argument* FindArgument(StringView name) const noexcept;

    // josa 자리가 하나라도 있는지다.
    bool UsesJosa() const noexcept;

    // 서식 자리를 뺀 글자(코드포인트) 수다(선택 인자는 가장 긴 case — Loc의 maxChars와 같은 셈).
    usize LiteralChars() const noexcept {
        return literalChars_;
    }

private:
    void Clear() noexcept;

    Array<Argument> arguments_;
    Array<Value> values_;
    Array<Choice> choices_;
    Array<Selector> selectors_;
    usize literalChars_ = 0;
};

} // namespace rocks
