#pragma once

#include <Object/AssetId.h>

namespace rocks::animation_tools_detail {

// 쿠킹이 이벤트의 설정 때문에 실패한 까닭을 알린다. 쿠킹의 진단에는 이벤트 번호만 들어간다. rule이
// null이면 설정의 문제가 아니므로 아무것도 하지 않는다.
void LogEventSettingsIssue(AssetId asset, uint32 event, const char* rule) noexcept;

} // namespace rocks::animation_tools_detail
