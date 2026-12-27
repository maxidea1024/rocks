#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// MotionWarping 모듈의 리플렉션 형식을 등록한다(의존 모듈 형식도 함께). 엔진은 모듈 로더가
// 등록하므로 엔진 밖 Registry(시험·도구)가 부른다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_MOTIONWARPING_API Result<void>
RegisterMotionWarpingTypes(ModuleRegistration& registration) noexcept;

// 구간 설정의 규칙(Docs/Design/MotionWarping 2.1절 "검증")을 애니메이션의 검증에 넣고 뺀다. 엔진은
// 모듈이 시작하고 끝날 때 부르므로 모듈 로더가 없는 시험과 도구만 부른다. 오류: 이미 넣었으면
// AlreadyExists다.
ROCKS_MOTIONWARPING_API Result<void> RegisterMotionWarpSettingsRules() noexcept;
ROCKS_MOTIONWARPING_API void UnregisterMotionWarpSettingsRules() noexcept;

} // namespace rocks
