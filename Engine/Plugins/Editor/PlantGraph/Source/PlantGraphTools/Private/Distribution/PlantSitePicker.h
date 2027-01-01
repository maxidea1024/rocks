#pragma once

#include "../Growth/PlantRandom.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <PlantGraph/Distribution/PlantConditionSettings.h>
#include <PlantGraph/Distribution/PlantConditionValues.h>

// 팔레트에서 자리에 어울리는 항목을 고른다(Docs/Design/Foliage 17.14절 — UE ConditionPicker).
namespace rocks::plant {

class PlantSitePicker {
public:
    static constexpr usize ConditionCount = 7;

    PlantSitePicker(const PlantConditionSettings& settings, int32 seed,
                    Allocator& allocator) noexcept;

    // 항목 하나를 더한다.
    Result<void> Add(const PlantConditionValues& values) noexcept;

    // 고를 때 쓰는 메모리다. 스레드마다 하나다.
    struct Scratch {
        struct Candidate {
            float score = 0.0f;
            float order = 0.0f;
            uint32 entry = 0;
        };

        explicit Scratch(Allocator& allocator) noexcept : candidates(allocator) {
        }

        Array<Candidate> candidates;
    };

    // 더한 차례로 센 항목의 번호다. 항목이 하나는 있어야 한다. 오류: 할당 실패.
    Result<uint32> Pick(const PlantConditionValues& site, uint64 key, uint32 index,
                        Scratch& scratch) const noexcept;

private:
    struct Values {
        float values[ConditionCount];
    };

    static Values ValuesOf(const PlantConditionValues& conditions) noexcept;

    const PlantConditionSettings& settings_;
    PlantRandom random_;
    Array<Values> entries_;
};

} // namespace rocks::plant
