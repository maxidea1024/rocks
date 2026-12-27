#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 찾은 볼륨 라이트맵 하나를 구별하는 값이다. 한 Level이 볼륨을 여럿 가질 수 있고(Tryout이 합친
// 레벨 인스턴스), 같은 Level의 볼륨도 다시 구우면 다른 것이다. 결과를 쥐어 두지 않고 이 값으로
// LevelLightingRegistry에서 다시 찾는다.
struct VolumeLightmapKey {
    // VolumeLightmapFound의 같은 이름 칸이다.
    ObjectHandle level;
    // 자료에서 그 볼륨의 VolumeLightmapEntry::levelInstance다.
    Guid levelInstance;
    uint64 serial = 0;
    bool isBase = false;

    friend bool operator==(const VolumeLightmapKey&, const VolumeLightmapKey&) noexcept = default;
};

template <>
struct Hash<VolumeLightmapKey> {
    uint64 operator()(const VolumeLightmapKey& key) const noexcept {
        // isBase는 levelInstance가 비었는가와 함께 정해진다.
        return HashCombine(HashCombine(Hash<ObjectHandle>{}(key.level), MixHash(key.serial)),
                           Hash<Guid>{}(key.levelInstance));
    }
};

} // namespace rocks
