#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

// 미리보기의 초벌이 뽑는 표본 수다(Docs/Design/Ignis 14.20.3절).
constexpr uint32 BakeDraftSamples(uint32 targetSamples) noexcept {
    constexpr uint32 TargetPerDraft = 64;
    constexpr uint32 MaxDraftSamples = 16;
    return math::Clamp(targetSamples / TargetPerDraft, 1u, MaxDraftSamples);
}

// 단위 하나의 표본을 나눠 더하는 구간들이다. 구간 i는 [ends[i − 1], ends[i])이고 마지막 끝은
// 목표다.
struct BakeSampleIntervals {
    // 처음 끝이 1이고 네 배씩 늘어도 uint32를 넘기 전에 끝난다.
    static constexpr uint32 MaxCount = 17;

    // 나누지 않은 구간 하나다.
    static constexpr BakeSampleIntervals Whole(uint32 targetSamples) noexcept {
        BakeSampleIntervals out;
        out.ends[0] = targetSamples;
        out.count = 1;
        return out;
    }

    // 초벌 표본 수의 네 배에서 시작해 네 배씩 늘린다. 마지막 구간이 앞의 합보다 작으면 앞 구간에
    // 합친다. 예: 초벌 16, 목표 1024면 끝은 64, 256, 1024다.
    static constexpr BakeSampleIntervals ForPreview(uint32 targetSamples,
                                                    uint32 draftSamples) noexcept {
        constexpr uint64 Growth = 4;
        BakeSampleIntervals out;
        for (uint64 end = draftSamples * Growth; end < targetSamples; end *= Growth) {
            out.ends[out.count] = static_cast<uint32>(end);
            ++out.count;
        }

        if (out.count > 0 && targetSamples - out.ends[out.count - 1] < out.ends[out.count - 1]) {
            --out.count;
        }

        out.ends[out.count] = targetSamples;
        ++out.count;
        return out;
    }

    uint32 ends[MaxCount] = {};
    uint32 count = 0;
};

} // namespace rocks::ignis
