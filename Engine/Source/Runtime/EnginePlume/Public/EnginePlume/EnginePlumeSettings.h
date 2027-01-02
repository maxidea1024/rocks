#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// EnginePlume의 CVar(plume.debug_draw.*, plume.static_mesh.*, plume.collision.*,
// plume.collections.*, plume.channels.*)를 설정 문맥 context에 등록한다(Docs/Design/Plume/
// 12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.12절). 엔진 호스트는 모듈
// RegisterSettings가 같은 일을 하므로 부르지 않는다. 모듈 관리자 없이 World를 돌리는 도구·시험이
// 콘솔 줄로 값을 바꾸려면 시작 전에 부른다.
//
// 사용 예:
//   config::ConfigContext& context = fixture.Context();
//   if (auto registered = RegisterEnginePlumeSettings(context); !registered) { return registered; }
//   context.ExecuteConsoleLine("plume.channels.warn_on_late_writes false", nullptr);
//
// 오류: 등록 오류(같은 이름이 이미 있으면 AlreadyExists 등 — ConfigContext::Register). 앞에서 올린
// 변수는 남는다. 수명: 등록은 context가 살아 있는 동안이다.
ROCKS_ENGINEPLUME_API Result<void>
RegisterEnginePlumeSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
