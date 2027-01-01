#pragma once

#include <AssetRuntime/AssetManager.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <World/World.h>

namespace rocks {

// World의 에셋 매니저다(ComponentAssetLoader가 가진 것 — 로더나 매니저가 없으면 null, Docs/Design/
// Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6절·10.21-Pu7eRenderConnection.ko.md
// 10.21.5절). 기본 에셋 찾기와 메시 정보 찾기가 함께 쓴다.
//
// 사용 예:
//   AssetManager* manager = PlumeWorldAssetManager(world);
//   if (manager == nullptr) { ... 에셋 매니저 없는 World ... }
//
// 스레드: World 게임 스레드 전용이다.
inline AssetManager* PlumeWorldAssetManager(World& world) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->Manager() : nullptr;
}

} // namespace rocks
