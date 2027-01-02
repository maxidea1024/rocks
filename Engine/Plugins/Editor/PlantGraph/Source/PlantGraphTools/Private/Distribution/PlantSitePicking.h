#pragma once

#include "../Body/PlantBodyWork.h"
#include "PlantSitePicker.h"

#include <Base/NumericLimits.h>
#include <PlantGraphTools/Distribution/PlantSite.h>

namespace rocks::plant {

// 고르지 않은 자리다.
inline constexpr uint32 NoPlantPick = NumericLimits<uint32>::Max();

// 자리마다 picker가 고른 항목의 번호를 picked에 쓴다(Docs/Design/Foliage 17.14절).
// `isSkipped(site)`가 참인 자리는 고르지 않고 NoPlantPick이다. isSkipped는 여러 스레드에서 부른다.
// 오류: 취소, 할당 실패.
template <class Skip>
Result<void> PickForPlantSites(const PlantSitePicker& picker, const PlantSkeleton& skeleton,
                               Span<const PlantSite> sites, const PlantBodyWork& work,
                               const Skip& isSkipped, Array<uint32>& picked) noexcept {
    if (auto sized = picked.TryResize(sites.Size()); !sized) {
        return sized;
    }

    constexpr usize SitesPerBatch = 1024;
    return work.ForEach(sites.Size(), SitesPerBatch,
                        [&](usize begin, usize end) noexcept -> ErrorCode {
                            PlantSitePicker::Scratch scratch(work.allocator);
                            for (usize at = begin; at < end; ++at) {
                                const PlantSite& site = sites[at];
                                picked[at] = NoPlantPick;
                                if (isSkipped(site)) {
                                    continue;
                                }

                                const PlantBranch& branch = skeleton.branches[site.branch];
                                const uint64 key = branch.key != 0 ? branch.key : branch.number;
                                auto entry = picker.Pick(site.conditions, key, site.index, scratch);
                                if (!entry) {
                                    return entry.Error();
                                }

                                picked[at] = entry.Value();
                            }

                            return ErrorCode::None;
                        });
}

} // namespace rocks::plant
