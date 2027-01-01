#pragma once

#include "../Body/PlantBodyWork.h"
#include "PlantBranchReader.h"
#include "PlantSitePose.h"

#include <Core/Math/Interval.h>
#include <PlantGraph/Distribution/PlantDistributionSettings.h>

// 자리의 값을 0–1로 늘이는 범위다(Docs/Design/Foliage 17.14절 — UE NormalizeConditions와
// NormalizedGradients).
namespace rocks::plant {

// 에틸렌이 문턱을 이만큼 넘는 것은 봐준다.
inline constexpr float EthyleneSlack = 0.001f;

class PlantSiteRanges {
public:
    PlantSiteRanges(const PlantDistributionSettings& settings, Allocator& allocator) noexcept
        : settings_(settings), branches_(allocator) {
    }

    // 쓰는 범위를 잰다. 쓰는 것이 없으면 재지 않는다. 오류: 할당 실패, 취소.
    Result<void> Measure(const PlantSiteSource& source, const PlantBranchLengths& lengths,
                         const CancelToken& cancel) noexcept;

    // 식물의 비율과 가지의 비율에서 나머지를 채운다.
    PlantSiteGradients Gradients(uint32 branch, float plant, float along) const noexcept;

    // 켠 조건의 값이다.
    PlantConditionValues Conditions(const PlantBranchSpot& spot, bool isTip) const noexcept;

private:
    // 비어 있을 수 있는 범위다. 비었거나 폭이 없으면 모든 값을 0으로 놓는다.
    struct Spread {
        float minimum = NumericLimits<float>::Max();
        float maximum = -NumericLimits<float>::Max();

        void Include(float value) noexcept;
        float Fraction(float value) const noexcept;
    };

    // 점에 놓을 수 있는지다.
    bool AllowsSite(const PlantBranchSpot& spot, float plant, float along) const noexcept;

    const PlantDistributionSettings& settings_;
    // 가지마다 가지의 비율의 범위다. 늘인 비율을 쓸 때만 있다.
    Array<Spread> branches_;
    Spread plant_;
    Spread light_;
    Spread radius_;
    Spread health_;
    Spread height_;
    Spread generation_;
};

} // namespace rocks::plant
