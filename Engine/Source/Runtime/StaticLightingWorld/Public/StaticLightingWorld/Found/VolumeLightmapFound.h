#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

// 볼륨 라이트맵 찾기 결과다(LevelLightingRegistry::FindVolume·ForEachVolume — Docs/Design/Ignis
// 14.6.8절, 9.5.2절 합치기). 수명 규칙은 LightmapInstanceFound와 같다(dataLevel의
// Unregistering까지).
//
// - level: 볼륨이 속한 World Level(대상 — 단독 Level은 자기, 인스턴스 Level은 그 인스턴스).
// - dataLevel: 자료를 가진 Level(인스턴스 Level이면 주 Level).
// - isBase: 대상이 주 Level이면 참이다(RS7e 합치기의 기준 볼륨 — UE AddToSceneData의 persistent
//   인자).
// - 층 byte는 lease로 읽는다(LightBakeLightFound와 같다).
struct VolumeLightmapFound {
    ObjectHandle level;
    ObjectHandle dataLevel;
    const VolumeLightmapEntry* entry = nullptr;
    const AssetLease* lease = nullptr;
    bool isBase = false;

    bool IsFound() const noexcept {
        return entry != nullptr;
    }
};

} // namespace rocks
