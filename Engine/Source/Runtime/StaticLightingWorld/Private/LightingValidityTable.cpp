#include <Base/Compiler.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include "LevelLightingCopy.h"

// 레벨 조명 자료의 판정 재료 사본이다(Docs/Design/Ignis 14.9.10절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

Result<void> LightingValidityTable::Assign(const LevelLightingData& data) noexcept {
    Clear();
    // 찾기는 정렬된 테이블을 전제로 한다.
    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    if (auto copied = Copy(data); !copied) {
        Clear();
        return copied;
    }

    fingerprintVersion_ = data.fingerprintVersion;
    publishId_ = data.publishId;
    return Result<void>::Success();
}

const LightmapInstanceEntry* LightingValidityTable::FindInstance(const LightBakeKey& key,
                                                                 uint32 lod) const noexcept {
    return FindLightmapInstance(instances_.View(), key, lod);
}

const LightBakeLightEntry*
LightingValidityTable::FindLight(const LightBakeKey& key) const noexcept {
    return FindBakedLight(lights_.View(), key);
}

const VolumeLightmapEntry*
LightingValidityTable::FindVolume(const Guid& levelInstance) const noexcept {
    return FindVolumeLightmap(volumes_.View(), levelInstance);
}

void LightingValidityTable::Clear() noexcept {
    fingerprintVersion_ = 0;
    publishId_ = Guid{};
    bakedLevels_.Clear();
    bakedLevelInstances_.Clear();
    instances_.Clear();
    lights_.Clear();
    volumes_.Clear();
}

Result<void> LightingValidityTable::Copy(const LevelLightingData& data) noexcept {
    if (auto copied = bakedLevels_.TryAppend(data.bakedLevels.View()); !copied) {
        return copied;
    }

    if (auto copied = bakedLevelInstances_.TryAppend(data.bakedLevelInstances.View()); !copied) {
        return copied;
    }

    for (const LightmapInstanceEntry& entry : data.instances) {
        auto slot = instances_.TryEmplaceBack(instances_.GetAllocator());
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (auto copied = CopyLightmapInstanceEntry(*slot.Value(), entry); !copied) {
            return copied;
        }
    }

    if (auto copied = lights_.TryAppend(data.lights.View()); !copied) {
        return copied;
    }

    for (const VolumeLightmapEntry& entry : data.volumes) {
        auto slot = volumes_.TryEmplaceBack(volumes_.GetAllocator());
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (auto copied = CopyVolumeLightmapEntry(*slot.Value(), entry); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace rocks
