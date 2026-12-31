#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 모듈 규칙(`<모듈>.Build.cs`)에서 시험 전용 선언을 읽는다(Docs/Design/BuildTargets 3.3절 BD62,
// Docs/Design/Localization 7.3절 "루트와 모듈 찾기"). 규칙은 C#이라 commandlet이 평가할 수 없으므로
// 선언의 한 가지 꼴을 토큰으로 찾는다. 읽은 값이 규칙을 평가한 값과 같은지는 정책 검사가 본다.
namespace rocks {

enum class BuildRuleTestOnly : uint8 {
    // 선언이 없다(보통 모듈).
    Undeclared,
    // `protected override bool TestOnly => true;`
    True,
    // `protected override bool TestOnly => false;`
    False,
    // `bool TestOnly`가 있지만 위 꼴이 아니라 값을 알 수 없다.
    Unreadable
};

struct BuildRuleTestOnlyScan {
    BuildRuleTestOnly value = BuildRuleTestOnly::Undeclared;
    // 선언의 이름이 있는 자리다(1부터 — 선언이 없으면 0).
    uint32 line = 0;
    uint32 column = 0;
};

// rules(규칙 파일의 내용)의 첫 TestOnly 선언을 읽는다. 주석과 문자열 안의 글자는 선언이 아니다.
// 할당하지 않고 실패하지 않는다.
//
// 사용 예:
//   if (ScanBuildRuleTestOnly(rules).value == BuildRuleTestOnly::True) { /* 건너뛴다 */ }
BuildRuleTestOnlyScan ScanBuildRuleTestOnly(StringView rules) noexcept;

} // namespace rocks
