#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Plume 모듈의 리플렉션 타입(자산 클래스·저장 struct·enum — Docs/Design/Plume/04-AssetModel.ko.md
// 4.11절)을 등록한다. 의존 모듈(AssetRuntime·NodeGraph)의 타입도 생성 등록 코드가 먼저 등록한다.
// 이미 등록되어 있으면 아무것도 하지 않는다. 실패: ModuleRegistration의 오류.
//
// 사용 예:
//   if (auto registered = RegisterPlumeTypes(registration); !registered) { return registered; }
ROCKS_PLUME_API Result<void> RegisterPlumeTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
