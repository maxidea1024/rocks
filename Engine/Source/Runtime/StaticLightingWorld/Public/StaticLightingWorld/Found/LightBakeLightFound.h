#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>

namespace rocks {

// 광원 찾기 결과다(LevelLightingRegistry::FindLight — Docs/Design/Ignis 14.6.8절). 수명 규칙은
// LightmapInstanceFound와 같다. 깊이 맵 byte는 lease로 읽는다(패키지 안 bulk는
// AssetManager::With 안 Package::BulkBytes, sidecar bulk는 AssetManager::OpenStreamedBulk).
struct LightBakeLightFound {
    ObjectHandle level;
    const LightBakeLightEntry* entry = nullptr;
    const AssetLease* lease = nullptr;

    bool IsFound() const noexcept {
        return entry != nullptr;
    }
};

} // namespace rocks
