// 겹친 두 식물 가운데 남을 것(Docs/Design/Foliage 13.3절의 겹침).
#include "FoliageSpawnFight.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnRandom.h"

namespace rocks {

namespace {

// 두 원이 이 비율만큼 파고들어야 겹친 것이다. 두 반지름의 합만큼 떨어뜨려 놓은 씨앗이 좌표의
// 반올림으로 부딪히지 않게 한다.
constexpr double FoliageTouchSlack = 1.0 - 1.0e-6;

bool FoliageCirclesMeet(double square, double radius, double otherRadius) noexcept {
    const double sum = (radius + otherRadius) * FoliageTouchSlack;
    return square < sum * sum;
}

template <typename T>
int32 CompareFoliageValue(T value, T other) noexcept {
    return value < other ? -1 : (other < value ? 1 : 0);
}

} // namespace

int32 CompareFoliageStrength(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& weak,
                             const FoliageSpawnPlant& strong) noexcept {
    const int32 priority = CompareFoliageValue(plan.types[weak.type].overlapPriority,
                                               plan.types[strong.type].overlapPriority);
    if (priority != 0) {
        return priority;
    }

    const int32 age = CompareFoliageValue(weak.age, strong.age);
    return age != 0 ? age : CompareFoliageValue(weak.scale, strong.scale);
}

bool LosesFoliageFight(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& weak,
                       const FoliageSpawnPlant& strong) noexcept {
    const FoliageSpawnTypeValues& type = plan.types[weak.type];
    const FoliageSpawnTypeValues& other = plan.types[strong.type];
    const double scale = static_cast<double>(weak.scale);
    const double otherScale = static_cast<double>(strong.scale);
    const double square =
        FoliageSquaredLength(weak.place.x - strong.place.x, weak.place.y - strong.place.y);

    if (FoliageCirclesMeet(square, static_cast<double>(type.collisionRadius) * scale,
                           static_cast<double>(other.collisionRadius) * otherScale)) {
        return true;
    }

    return !type.canGrowInShade &&
           FoliageCirclesMeet(square, static_cast<double>(type.shadeRadius) * scale,
                              static_cast<double>(other.shadeRadius) * otherScale);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
