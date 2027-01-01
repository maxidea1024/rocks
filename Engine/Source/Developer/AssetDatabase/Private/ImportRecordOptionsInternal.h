#pragma once

#include <Base/Guid.h>

namespace rocks::asset_database_detail {

// 옵션 Record(schema = 옵션 struct id, version = 그 버전)의 필드다: 옵션 값의 정규 JSON 텍스트
// (리플렉션 JSON 표기 — 재임포트는 기본값 struct에 다시 대입한다, 7.1절 18). 임포트가 쓰고
// ReadImportRecordOptions가 읽는다.
inline constexpr Guid ImportOptionsTextField{0, 1};

} // namespace rocks::asset_database_detail
