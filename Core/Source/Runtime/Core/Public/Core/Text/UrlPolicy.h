#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/UrlVerdict.h>

namespace rocks {

// 열어도 되는 URL인지 판정한다(Docs/Design/UiToolkit 27.10절 — UI·게임·에디터 공용). UE는 스킴을
// 거의 거르지 않아 ShellExecute가 실행 파일 경로도 연다(FURLRequestFilter는 선택) — Rocks는 허용
// 스킴 목록이 기본이다.
//
// 판정 순서: 빈 값 → 길이(MaxUrlBytes) → RFC 3986 문법(TryParseUri — 공백·제어 문자·큰따옴표·
// 비ASCII·잘못된 %HH 거부, 앞뒤 공백도 문법 오류다) → 스킴 없음 → 한 글자 스킴 → 허용 목록(대소문자
// 무시). 비ASCII는 문법 오류라 유니코드 방향 제어 같은 표시 위조 문자도 걸러진다. 국제화 주소는
// percent-encoding해서 넘긴다.
//
// 기본 허용 스킴은 http·https·mailto다(생성 때 단다). 앱이 더하거나 뺀다.
//
// 사용 예:
//   UrlPolicy policy(allocator);
//   (void)policy.AllowScheme("steam");
//   if (auto opened = OpenUrl(policy, url); !opened) { ... }
class ROCKS_CORE_API UrlPolicy {
public:
    // URL 길이 상한(byte)이다(브라우저·셸 명령줄 한도).
    static constexpr usize MaxUrlBytes = 2048;

    // 기본 스킴을 단다. 담지 못하면(할당 실패) 그 스킴은 빠지고 경고 로그다(그 스킴 링크는 거부 —
    // 허용 쪽으로 틀리지 않는다).
    explicit UrlPolicy(Allocator& allocator) noexcept;

    UrlVerdict Check(StringView url) const noexcept;

    // 스킴 이름(콜론 없이)을 허용한다. 이미 있으면 그대로다. RFC 3986 스킴 문법이 아니거나 한
    // 글자면 InvalidArgument다.
    Result<void> AllowScheme(StringView scheme) noexcept;
    // 허용 목록에서 뺀다. 없었으면 false다.
    bool DisallowScheme(StringView scheme) noexcept;
    bool IsSchemeAllowed(StringView scheme) const noexcept;
    usize SchemeCount() const noexcept;

private:
    Array<String> schemes_;
};

} // namespace rocks
