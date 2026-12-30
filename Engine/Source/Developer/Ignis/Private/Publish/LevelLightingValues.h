#pragma once

#include "LightmapTextureHandles.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>
#include <Object/ObjectAccessContext.h>
#include <StaticLighting/LevelLightingData.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::bake_publish {

// LevelLightingData의 내용 전부다. 새 값을 넣을 때와 실패해서 되돌릴 때 같은 함수로 객체와
// 맞바꾼다.
//
// 예:
//   LevelLightingValues values(data.instances.GetAllocator());
//   ... values를 채운다 ...
//   if (!values.Swap(registry, access, asset)) { return; }   // 이제 values는 옛 내용이다
//   if (!save()) { (void)values.Swap(registry, access, asset); }
struct LevelLightingValues {
    // allocator는 그 객체의 배열이 쓰는 것이다. 배열째 맞바꾸므로 다르면 안 된다.
    explicit LevelLightingValues(Allocator& allocator) noexcept
        : backendVersion(allocator), bakedLevels(allocator), bakedLevelInstances(allocator),
          atlases(allocator), instances(allocator), lights(allocator), volumes(allocator) {
    }

    // asset(LevelLightingData)의 내용과 맞바꾼다. asset의 패키지가 열려 있어야 한다.
    //
    // 실패하면 이 값은 그대로다. 객체도 대개 그대로지만, 메모리가 모자라 atlas 목록을 되돌리지
    // 못했으면 isBroken이 참이 된다. 그때는 패키지를 닫아 버린다.
    Result<void> Swap(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle asset) noexcept;

    Guid publishId;
    ContentHash bakeSceneRevision;
    ContentHash checksum;
    uint64 seed = 0;
    String backendVersion;
    uint64 levelFingerprint = 0;
    uint64 bakeFingerprint = 0;
    LightBakeBackend bakedBackend = LightBakeBackend::Cpu;
    LightBakeQuality bakedQuality = LightBakeQuality::Medium;
    LightBakeWorldSettings bakedSettings;
    uint32 formatVersion = LevelLightingDataFormatVersion;
    uint32 fingerprintVersion = 0;
    Array<Guid> bakedLevels;
    Array<Guid> bakedLevelInstances;
    Array<LightmapTextureHandles> atlases;
    Array<LightmapInstanceEntry> instances;
    Array<LightBakeLightEntry> lights;
    Array<VolumeLightmapEntry> volumes;
    bool isBroken = false;
};

} // namespace rocks::bake_publish
