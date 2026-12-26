#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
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
    // 자료를 올린 판이다. 같은 Level을 다시 구우면 달라진다(0이면 찾지 못했다).
    uint64 serial = 0;

    bool IsFound() const noexcept {
        return entry != nullptr;
    }
};

} // namespace rocks
