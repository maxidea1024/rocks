// 일 나누기 probe(Common/WorkDistributionProbes.rsf)의 크기와 입력이다. 셰이더와 Sandbox
// WorkDistributionSelfTest.cpp가 함께 include한다.
#pragma once

#define WORK_PROBE_GROUPS 10
#define WORK_PROBE_LANES 32
// 스레드 하나가 만드는 일의 상한이다.
#define WORK_PROBE_ITEMS 1000

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define WORK_PROBE_UINT uint
#define WORK_PROBE_FUNCTION
#else
#include <Base/Types.h>
namespace sandbox::engine_shader_probe {
#define WORK_PROBE_UINT rocks::uint32
#define WORK_PROBE_FUNCTION inline
#endif

// 그룹 group의 스레드 lane이 만드는 일의 수다. 그룹마다 모양이 다르다.
WORK_PROBE_FUNCTION WORK_PROBE_UINT WorkProbeItemCount(WORK_PROBE_UINT group,
                                                       WORK_PROBE_UINT lane) {
    WORK_PROBE_UINT count = 0u;
    if (group == 0u) {
        // 모두 하나씩: 한 번에 끝나고 모으지 않는다.
        count = 1u;
    } else if (group == 1u) {
        // 모두 없음
        count = 0u;
    } else if (group == 2u) {
        // 하나만 아주 많다.
        count = lane == 13u ? 1000u : 0u;
    } else if (group == 3u) {
        // 하나만 아주 많고 나머지는 하나씩이다.
        count = lane == 13u ? 997u : 1u;
    } else if (group == 4u) {
        // 0이 섞인 0–6
        count = ((lane * 2654435761u) >> 16) % 7u;
    } else if (group == 5u) {
        // 마지막 스레드만 하나
        count = lane == 31u ? 1u : 0u;
    } else if (group == 6u) {
        // 첫 스레드만 둘
        count = lane == 0u ? 2u : 0u;
    } else if (group == 7u) {
        // 모두 32개씩: 준 쪽의 끝이 늘 한 번의 끝에 온다.
        count = 32u;
    } else if (group == 8u) {
        // 0이 없고 고르지 않다.
        count = lane * 5u + 1u;
    } else {
        // 짝수 스레드만 33개씩이다.
        count = (lane & 1u) == 0u ? 33u : 0u;
    }

    return count;
}

#undef WORK_PROBE_FUNCTION
#undef WORK_PROBE_UINT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace sandbox::engine_shader_probe
#endif
