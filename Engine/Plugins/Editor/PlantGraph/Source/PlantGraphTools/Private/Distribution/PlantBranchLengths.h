#pragma once

#include <Core/Containers/Array.h>
#include <PlantGraphTools/Distribution/PlantSiteFinding.h>

namespace rocks::plant {

// 가지의 길이들이다(Docs/Design/Foliage 17.13절). 모두 점의 자리에서 잰다.
struct PlantBranchLengths {
    explicit PlantBranchLengths(Allocator& allocator) noexcept
        : along(allocator), lengths(allocator), bases(allocator) {
    }

    // 오류: 길이가 유한하지 않으면 InvalidArgument, 할당 실패.
    Result<void> Measure(const PlantSiteSource& source) noexcept;

    // 식물의 비율이다. 밑동에서 0, 모든 가지의 끝에서 1이다.
    float PlantGradient(uint32 branch, float branchGradient) const noexcept {
        return bases[branch] + (1.0f - bases[branch]) * branchGradient;
    }

    // 점마다 그 가지의 밑동에서 잰 길이(cm)다.
    Array<float> along;
    // 가지마다 길이와, 밑동의 식물의 비율이다.
    Array<float> lengths;
    Array<float> bases;
    float longest = 0.0f;
    float average = 0.0f;
};

} // namespace rocks::plant
