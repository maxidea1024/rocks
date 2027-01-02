#pragma once

#include <Base/Types.h>
#include <RenderBase/PipelineCreationCause.h>

namespace rocks::render {

// 지금까지 만든 파이프라인의 합계다(Docs/Design/PipelinePrewarm 4.2절). 시간은 모두 잰 값(ns)이다.
struct PipelineCreationStats {
    // 원인마다 만든 수다(PipelineCreationCause 순서). 실패는 넣지 않는다.
    uint64 created[PipelineCreationCauseCount] = {};
    uint64 failed = 0;
    // 드라이버 시간의 합과 최댓값이다. 실패한 만들기의 시간도 넣는다.
    uint64 driverNanoseconds = 0;
    uint64 driverNanosecondsMax = 0;
    // 렌더 lane이 막힌 시간의 합과 최댓값이다.
    uint64 blockedNanoseconds = 0;
    uint64 blockedNanosecondsMax = 0;
    // 한도(PipelineCreationSettings::hitchThresholdMs) 이상 막힌 수다.
    uint64 hitches = 0;
    // 파이프라인을 만든 프레임의 수, lane 시간 합, 그 안에서 막힌 시간 합이다.
    uint64 creatingFrames = 0;
    uint64 creatingFrameNanoseconds = 0;
    uint64 creatingBlockedNanoseconds = 0;
    // 미리 만든 것 가운데 그리는 데 쓴 수다.
    uint64 firstUses = 0;
    // 하나도 만들지 않았지만 미리 만든 것을 처음 쓴 프레임의 수와 lane 시간 합이다.
    uint64 firstUseFrames = 0;
    uint64 firstUseFrameNanoseconds = 0;
    // 만들지도, 미리 만든 것을 처음 쓰지도 않은 프레임의 수와 lane 시간 합이다.
    uint64 quietFrames = 0;
    uint64 quietFrameNanoseconds = 0;

    // 만든 수(실패 제외)다.
    uint64 Created() const noexcept {
        uint64 sum = 0;
        for (const uint64 count : created) {
            sum += count;
        }

        return sum;
    }

    // 만든 프레임에서 막힌 시간을 뺀 평균(ns)이다. 조용한 프레임의 평균보다 많이 길면 드라이버가
    // 컴파일을 첫 그리기까지 미룬 것일 수 있다(4.3절). 그런 프레임이 없으면 0이다.
    uint64 CreatingFrameRest() const noexcept {
        return creatingFrames == 0 || creatingFrameNanoseconds < creatingBlockedNanoseconds
                   ? 0
                   : (creatingFrameNanoseconds - creatingBlockedNanoseconds) / creatingFrames;
    }

    // 미리 만든 것을 처음 쓴 프레임의 평균(ns)이다. 조용한 프레임보다 많이 길면 드라이버가 미리
    // 만들 때 일을 끝내지 않은 것이다. 그런 프레임이 없으면 0이다.
    uint64 FirstUseFrameAverage() const noexcept {
        return firstUseFrames == 0 ? 0 : firstUseFrameNanoseconds / firstUseFrames;
    }

    // 조용한 프레임의 평균(ns)이다. 그런 프레임이 없으면 0이다.
    uint64 QuietFrameAverage() const noexcept {
        return quietFrames == 0 ? 0 : quietFrameNanoseconds / quietFrames;
    }

    friend constexpr bool operator==(const PipelineCreationStats&,
                                     const PipelineCreationStats&) noexcept = default;
};

} // namespace rocks::render
