#pragma once

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::foliage {

// 식생의 콘솔 변수와 품질 묶음 quality.foliage를 context에 등록한다(Docs/Design/Foliage 8.7절).
// 제품에서는 Foliage 모듈의 수명 객체가 부른다. 모듈 객체 없이 식생을 보이는 시험만 직접 부른다.
//
// 인자: context는 아직 CompleteStartup하지 않은 설정 문맥이다. 오류: 등록 오류를 그대로 돌려준다.
// 사용 예:
//   if (foliage::RegisterFoliageConsoleSettings(context) && context.Sync() &&
//       context.CompleteStartup()) { /* World를 이 문맥으로 만든다 */ }
ROCKS_FOLIAGE_API Result<void>
RegisterFoliageConsoleSettings(config::ConfigContext& context) noexcept;

} // namespace rocks::foliage
