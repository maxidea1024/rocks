#pragma once

namespace rocks {

class AssetManager;
class World;

// world가 에셋을 읽는 곳이다(Docs/Design/EngineRuntime 33장). 게임이면 EngineAssetsSubsystem의
// 것이고, 에디터처럼 바깥이 AssetManager를 준 World면 그것이다. 둘 다 없으면 null이다. World
// Subsystem이 Initialize에서 부른다. 받은 것은 World보다 오래 산다.
//
// 사용 예:
//   Result<void> CueSubsystem::Initialize(World& world) noexcept {
//       AssetManager* const manager = FindAssetManager(world);
//       return manager != nullptr ? BindManager(*manager) : Result<void>::Success();
//   }
ROCKS_ENGINEASSETS_API AssetManager* FindAssetManager(World& world) noexcept;

} // namespace rocks
