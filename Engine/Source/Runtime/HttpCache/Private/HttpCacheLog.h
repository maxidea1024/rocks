#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::http {

// HttpCache 모듈의 로그 범주다(디스크 저장소 오류·조용히 넘기면 안 되는 대체 경로). URL·요청 헤더는
// 넣지 않는다(Docs/Design/Networking/HttpRequest.ko.md 4절).
inline constexpr LogCategory LogHttpCache{"HttpCache"};

} // namespace rocks::http
