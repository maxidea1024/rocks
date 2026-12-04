#pragma once

#include <Localization/Catalog.h>

namespace rocks {

// 코드 문구(Loc)의 정체성이다(Docs/Design/Localization 4.3절). 파생 도메인은 입력 형식이나 해시를
// 바꾸면 새 판 이름을 쓴다(지금 값을 가진 번역이 조용히 다른 자리로 옮겨 가거나 낡음으로 바뀌지
// 않게).
inline constexpr StringView CodeKeyTextIdDomain = "Rocks.Text.CodeKey.v2";
inline constexpr StringView CodeTextSourceDomain = "Rocks.Text.CodeSource.v1";

// 키의 TextId다: DeriveGuid(CodeKeyTextIdDomain, [key]). 원문은 넣지 않는다(원문을 고쳐도 번역
// 자리가 같고 낡음 표시만 붙는다). 키는 하나의 이름 공간이다(파일·모듈 namespace 없음). 빈 키도
// 계산한다(검사는 Loc이 컴파일 때 한다).
//
// 사용 예:
//   const TextId id = CodeKeyTextId("Transform.Copy");
ROCKS_LOCALIZATION_API TextId CodeKeyTextId(StringView key) noexcept;

// 원문의 revision이다: DeriveGuid(CodeTextSourceDomain, [source])의 high, 0이면 1(Text::Localized는
// 0을 받지 않는다). 원문이 바뀌면 값이 바뀌어 번역이 낡음으로 진단된다.
ROCKS_LOCALIZATION_API uint64 CodeTextSourceRevision(StringView source) noexcept;

} // namespace rocks
