#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::http {

// HttpRequest 모듈의 로그 범주다(전송 백엔드 실패·전역 초기화). URL은 로그에 넣지 않는다
// (Docs/Design/Networking/HttpRequest.ko.md 4절 — 질의 문자열에 비밀이 있을 수 있다).
inline constexpr LogCategory LogHttpRequest{"HttpRequest"};

} // namespace rocks::http
