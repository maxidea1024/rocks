#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 볼륨이 심은 식생이 있는지 답하고 기억한다(Docs/Design/Foliage 13.9절). 세부 정보의 단추는
// 프레임마다 묻는다. 그 볼륨을 아는 칸이 그대로면 식생을 다시 보지 않는다.
//
// 사용 예:
//   if (planted.HasPlants(world, volume)) { ... }
//
// 늘 같은 world로 부른다. 스레드: World의 게임 스레드 전용이다.
class FoliagePlantedVolumes {
public:
    // volume(FoliageVolume)이 심은 식생이 하나라도 있는지다. 레벨을 읽지 못하면 거짓이다.
    bool HasPlants(World& world, ObjectHandle volume) noexcept;

    // 기억한 답이 없어 식생을 본 수다.
    usize Searches() const noexcept {
        return searches_;
    }

private:
    struct Known {
        // 볼륨을 아는 칸과 그 묶음의 지금 모습이다.
        uint64 stamp = 0;
        bool hasPlants = false;
    };

    // 넘으면 모두 잊는다. 지운 볼륨의 것이 끝없이 쌓이지 않는다.
    static constexpr usize MaxKnown = 256;

    HashMap<ObjectHandle, Known> known_{FoliageAllocator()};
    usize searches_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
