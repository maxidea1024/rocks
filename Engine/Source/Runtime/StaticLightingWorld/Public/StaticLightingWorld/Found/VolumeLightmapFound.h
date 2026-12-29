#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/BulkData.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>
#include <StaticLightingWorld/Found/VolumeLightmapKey.h>

namespace rocks {

// 볼륨 라이트맵 찾기 결과다(LevelLightingRegistry::FindVolume·ForEachVolume — Docs/Design/Ignis
// 14.6.8절, 9.5.2절 합치기). 수명 규칙은 LightmapInstanceFound와 같다(dataLevel의
// Unregistering까지).
//
// - level: 볼륨이 속한 World Level(대상 — 단독 Level은 자기, 인스턴스 Level은 그 인스턴스, 본문을
//   주 Level에 합친 인스턴스는 주 Level).
// - dataLevel: 자료를 가진 Level(인스턴스 Level이면 주 Level).
// - isBase: 대상이 주 Level이면 참이다(RS7e 합치기의 기준 볼륨 — UE AddToSceneData의 persistent
//   인자).
// - isCell: 스트리밍 셀이 자기 몫으로 가진 고운 벽돌이면 참이다(14.17.7절).
// - serial: 자료를 올릴 때마다 새로 매기는 번호다(LightmapInstanceFound와 같다). 같은 Level의
//   볼륨이 다시 구운 것으로 바뀌었는지 안다.
// - packed: 벽돌 층을 모두 이은 bulk다(LightingPart::packedVolume). 층마다 bulk가 있으면 null이다.
// - 층 byte는 lease로 읽는다(VolumeLightmapLoad).
struct VolumeLightmapFound {
    ObjectHandle level;
    ObjectHandle dataLevel;
    const VolumeLightmapEntry* entry = nullptr;
    const AssetLease* lease = nullptr;
    const BulkDataRef* packed = nullptr;
    uint64 serial = 0;
    bool isBase = false;
    bool isCell = false;

    bool IsFound() const noexcept {
        return entry != nullptr;
    }

    // 찾은 결과일 때만 부른다.
    VolumeLightmapKey Key() const noexcept {
        return VolumeLightmapKey{level, entry->levelInstance, serial, isBase};
    }
};

} // namespace rocks
