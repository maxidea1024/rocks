// 레벨 조명 자료 에셋의 테이블 검사와 찾기(Docs/Design/Ignis 14.6.4절).
#include <Base/Compiler.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/LevelLightingSearch.h>

#include "LightingTables.h"

namespace rocks {

namespace {

Result<void> LevelLightingCorrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> LevelLightingData::Validate() const noexcept {
    if (formatVersion != LevelLightingDataFormatVersion) {
        return LevelLightingCorrupt();
    }

#if ROCKS_WITH_EDITOR_DATA
    // 실제로 쓴 백엔드만 담는다(Auto는 고르기 전 값이다 — 14.8.1절).
    if ((bakedBackend != LightBakeBackend::Cpu && bakedBackend != LightBakeBackend::Gpu) ||
        static_cast<uint32>(bakedQuality) > static_cast<uint32>(LightBakeQuality::Production)) {
        return LevelLightingCorrupt();
    }
#endif

    return static_lighting::LightingTablesValid(atlases.Size(), instances.View(), lights.View(),
                                                volumes.View())
               ? Result<void>::Success()
               : LevelLightingCorrupt();
}

const LightmapInstanceEntry* LevelLightingData::FindInstance(const LightBakeKey& key,
                                                             uint32 lod) const noexcept {
    return FindLightmapInstance(instances.View(), key, lod);
}

const LightBakeLightEntry* LevelLightingData::FindLight(const LightBakeKey& key) const noexcept {
    return FindBakedLight(lights.View(), key);
}

const VolumeLightmapEntry* LevelLightingData::FindVolume(const Guid& levelInstance) const noexcept {
    return FindVolumeLightmap(volumes.View(), levelInstance);
}

const LightmapInstanceEntry* FindLightmapInstance(Span<const LightmapInstanceEntry> instances,
                                                  const LightBakeKey& key, uint32 lod) noexcept {
    usize low = 0;
    usize high = instances.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const LightmapInstanceEntry& entry = instances[middle];
        if (static_lighting::LightmapKeyLodLess(entry.key, entry.lod, key, lod)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < instances.Size() && instances[low].key == key && instances[low].lod == lod) {
        return &instances[low];
    }

    return nullptr;
}

const LightBakeLightEntry* FindBakedLight(Span<const LightBakeLightEntry> lights,
                                          const LightBakeKey& key) noexcept {
    usize low = 0;
    usize high = lights.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (LightBakeKeyLess(lights[middle].key, key)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < lights.Size() && lights[low].key == key) {
        return &lights[low];
    }

    return nullptr;
}

const VolumeLightmapEntry* FindVolumeLightmap(Span<const VolumeLightmapEntry> volumes,
                                              const Guid& levelInstance) noexcept {
    usize low = 0;
    usize high = volumes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(volumes[middle].levelInstance, levelInstance)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < volumes.Size() && volumes[low].levelInstance == levelInstance) {
        return &volumes[low];
    }

    return nullptr;
}

} // namespace rocks
