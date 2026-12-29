#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 키 검색어다(Docs/Design/InputActions 9.5절 — UE SKeySelector::GetSearchTokens). 공백으로 나눈
// 낱말이 모두 이름에 들어 있어야 맞는다. 큰따옴표로 묶은 것은 공백까지 한 낱말이다. 닫지 않은
// 따옴표는 글 끝까지다. ASCII 글자의 대소문자는 가리지 않는다.
//
// 사용 예:
//   InputKeySearch search(allocator);
//   if (search.TryAssign("left \"face button\"") && search.Matches("Gamepad Face Button Left")) {
//       ...
//   }
class InputKeySearch final {
public:
    explicit InputKeySearch(Allocator& allocator) noexcept;

    // 오류: 할당 실패 OutOfMemory(전의 검색어는 그대로다).
    Result<void> TryAssign(StringView text) noexcept;

    // 낱말이 없는지다(빈 글, 공백뿐, 빈 따옴표뿐). 그러면 무엇이나 맞는다.
    bool IsEmpty() const noexcept {
        return words_.IsEmpty();
    }

    bool Matches(StringView name) const noexcept;

    // 나눈 낱말이다(맞은 구간의 강조에 쓴다). 다음 TryAssign까지 유효하다.
    Span<const String> Words() const noexcept {
        return words_.View();
    }

private:
    Array<String> words_;
};

} // namespace rocks::editor
