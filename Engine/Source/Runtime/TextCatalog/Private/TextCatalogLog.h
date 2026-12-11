#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks::textcatalog {

// TextCatalog 모듈 로그 범주다(LoggingSystem — 문구는 영어).
// - LogTextCatalog: 읽기 전체를 멈추는 충돌(같은 키 다른 원문). 항목·파일 거부는 진단으로
//   돌려주고 로그는 부르는 쪽이 남긴다(Docs/Design/Localization 7.2절).
inline constexpr LogCategory LogTextCatalog{"TextCatalog"};

} // namespace rocks::textcatalog
