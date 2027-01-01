#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plant {

// 가지 하나의 빛을 모으는 값이다(Docs/Design/Foliage 16.4절). 아래 가지들을 먼저 더하고, 그 가지의
// 싹트지 않은 눈들의 평균을 더한 뒤 Light를 부른다.
struct PlantBranchLight {
    // 아래 가지 모두의 값이다.
    double sum = 0.0;
    float least = 0.0f;
    uint32 count = 0;

    void Add(float value) noexcept {
        least = count == 0 ? value : math::Min(least, value);
        sum += value;
        ++count;
    }

    void Add(const PlantBranchLight& other) noexcept {
        if (other.count > 0) {
            least = count == 0 ? other.least : math::Min(least, other.least);
            sum += other.sum;
            count += other.count;
        }
    }

    // 더한 것에서 가장 작은 하나를 빼고 평균한 값이다. 하나는 더했어야 한다.
    float Light() const noexcept {
        const double kept = count > 1 ? sum - least : sum;
        return static_cast<float>(kept / static_cast<double>(count > 1 ? count - 1 : 1));
    }
};

} // namespace rocks::plant
