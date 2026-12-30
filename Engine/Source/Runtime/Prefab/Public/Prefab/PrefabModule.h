#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Prefab 모듈의 리플렉션 타입(PrefabAsset·PrefabNodeInfo·PrefabNodeKind — Docs/Design/Prefab
// 11.4절)을 등록한다. 의존 모듈(World·WorldBody·AssetRuntime)의 타입도 생성 등록 코드가 먼저
// 등록한다. 이미 등록되어 있으면 아무것도 하지 않는다. 실패: ModuleRegistration의 오류.
//
// 사용 예:
//   auto registered = RegisterPrefabTypes(registration);
//   if (!registered) { return registered; }
ROCKS_PREFAB_API Result<void> RegisterPrefabTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
