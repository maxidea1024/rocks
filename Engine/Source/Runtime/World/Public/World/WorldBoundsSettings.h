#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 콘솔 영역 world와 월드 경계 판정 CVar world.bounds.disable_checks(bool, 기본 거짓 — UE
// WorldBounds.DisableChecks)를 등록한다(Docs/Design/WorldSettings 3.4.4절). World 모듈
// RegisterSettings가 부르고, 설정 문맥을 받은 World::Initialize도 그 문맥에 부른다(호스트 없이 직접
// 만든 문맥 — 시험·도구). 영역이 이미 있으면 그대로 쓰고, 같은 문맥에 두 번 불러도 된다(같은 핸들
// 등록은 멱등). 오류: 문맥 등록 오류 그대로. 스레드: 문맥의 게임 lane.
//
// 사용 예:
//   if (auto registered = RegisterWorldBoundsSettings(context); !registered) { ... }
ROCKS_WORLD_API Result<void> RegisterWorldBoundsSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
