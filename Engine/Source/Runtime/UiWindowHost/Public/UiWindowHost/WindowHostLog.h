#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::ui {

// 창 호스트 모듈의 로그 카테고리다(Docs/Design/UiToolkit 33장). 창 서비스 부착 실패, 입력 라우팅
// 오류, 프레임 시간 통계(--frame-stats), 엔진 없는 UI 렌더의 셰이더 연결 실패를 남긴다.
//
// 사용 예:
//   Log::Warning(LogUiWindowHost, "The link service could not be attached ({Error})", name);
inline constexpr LogCategory LogUiWindowHost{"UiWindowHost"};

} // namespace rocks::ui
