#pragma once

#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>

namespace rocks {

// world의 엔진이 동기 구간(EngineBlockingSection) 안인지다. 엔진 없이 만든 World면 거짓이다. 편입은
// 게임 코드의 수명 hook을 부르므로 이 안에서 하지 않는다(그 hook까지 동기 로드가 된다).
inline bool IsInBlockingSection(const World& world) noexcept {
    const auto* assets = GetEngineSubsystem<EngineAssetsSubsystem>(world);
    return assets != nullptr && assets->OwnerEngine().IsBlockingAllowed();
}

} // namespace rocks
