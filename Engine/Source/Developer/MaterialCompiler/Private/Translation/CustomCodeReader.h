#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

#include "CustomCodeToken.h"

// Custom HLSL 본문을 컴파일러가 보는 토큰으로 읽는다(Docs/Design/MaterialSystem 6.13절 MS2f5).
// 주석과 공백은 건너뛰고, 문자열과 문자 리터럴은 통째로 토큰 하나다. 문법은 보지 않는다.
//
// 사용 예:
//   CustomCodeReader reader(code);
//   for (CustomCodeToken token = reader.Next(); token.kind != CustomCodeTokenKind::End;
//        token = reader.Next()) {
//       if (token.IsWord("discard")) { ... }
//   }
namespace rocks::material::detail {

class CustomCodeReader {
public:
    // code를 빌린다(읽는 동안 살아 있어야 한다).
    explicit CustomCodeReader(StringView code) noexcept : code_(code) {
    }

    // 다음 토큰이다. 끝이면 End이고, 그 뒤로도 End다.
    CustomCodeToken Next() noexcept;

    // 지금까지 건너뛴 주석이 있는가(닫히지 않은 것 포함)다.
    bool SawComment() const noexcept {
        return comment_;
    }

    // 닫히지 않은 /* 를 만났는가다.
    bool SawUnterminatedComment() const noexcept {
        return unterminatedComment_;
    }

    // 닫히지 않은 문자열이나 문자 리터럴을 만났는가다.
    bool SawUnterminatedString() const noexcept {
        return unterminatedString_;
    }

private:
    // at_을 다음 토큰의 첫 문자나 끝으로 옮긴다.
    void SkipBlank() noexcept;

    StringView code_;
    usize at_ = 0;
    bool comment_ = false;
    bool unterminatedComment_ = false;
    bool unterminatedString_ = false;
};

} // namespace rocks::material::detail
