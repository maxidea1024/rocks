#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// User 매개변수 이름공간 앞머리다(UE FNiagaraConstants::UserNamespace — 매개변수 저장소
// redirection, 컴파일 결과 읽기, 렌더러 매개변수 리더가 같이 쓴다). 비교는 ASCII 대소문자 무시다.
//
// 사용 예:
//   if (name.StartsWith(PlumeUserPrefix, StringComparison::IgnoreAsciiCase)) { ... }
inline constexpr StringView PlumeUserPrefix = "User.";

} // namespace rocks
