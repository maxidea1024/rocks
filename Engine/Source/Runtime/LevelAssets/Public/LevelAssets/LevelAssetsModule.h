#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// LevelAssets 모듈의 리플렉션 타입(LevelAsset·LevelEntityLevel·LevelComponentData — 본문 표
// struct는 WorldBody — Docs/Design/LevelPackage 2.2절)을 등록한다. 의존 모듈(AssetRuntime)의 타입도
// 생성 등록 코드가 먼저 등록한다. 이미 등록되어 있으면 아무것도 하지 않는다. 실패:
// ModuleRegistration의 오류.
//
// 사용 예:
//   auto registered = RegisterLevelAssetsTypes(registration);
//   if (!registered) { return registered; }
ROCKS_LEVELASSETS_API Result<void>
RegisterLevelAssetsTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
