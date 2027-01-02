#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 파이프라인을 만든 까닭이다(Docs/Design/PipelinePrewarm 4장). 고칠 곳이 서로 달라 나누어 센다.
enum class PipelineCreationCause : uint8 {
    // 요청한 적이 없어 렌더 lane이 그리기 직전에 만들었다. 모으기에 빠진 것이 있다.
    Missed,
    // 요청했지만 렌더 lane이 필요로 할 때까지 끝나지 않았다. 시간이 모자랐다.
    Late,
    // 미리 만들었다. 렌더 lane은 기다리지 않았다.
    Prewarm
};

inline constexpr usize PipelineCreationCauseCount = 3;

// 로그에 쓰는 영어 이름이다. 범위 밖이면 "Unknown"이다.
constexpr const char* PipelineCreationCauseName(PipelineCreationCause cause) noexcept {
    switch (cause) {
    case PipelineCreationCause::Missed:
        return "Missed";
    case PipelineCreationCause::Late:
        return "Late";
    case PipelineCreationCause::Prewarm:
        return "Prewarm";
    }

    return "Unknown";
}

} // namespace rocks::render
