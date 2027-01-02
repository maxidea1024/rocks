// 여러 번에 나눠 계산하는 노드의 한 걸음이다(Docs/Design/TextureGraph.ko.md 6.4절).
//
// - 상자 흐림: 너비 N인 상자를 M개씩 묶은 합(STEP_BOX_BLOCKS)을 만들고, 그 묶음 몇 개와 남은 화소를
//   더한다(STEP_BOX_SUM). 한 화소가 읽는 수가 N에서 약 2√N으로 줄고 결과는 같다.
// - 거리: 가장 가까운 흰 화소의 자리를 멀리서부터 절반씩 좁혀 퍼뜨린다(jump flooding).
// - 밝기 범위: 8 × 8 화소의 최솟값과 최댓값을 하나가 될 때까지 모은다.
#pragma once

#include "/Engine/Private/TextureGraph/TextureGraphInputs.rsh"

// 계산 번호다. C++ TextureShaderKernel의 Step 묶음과 같은 순서다.
#define STEP_BOX_BLOCKS 0u
#define STEP_BOX_SUM 1u
#define STEP_SEED 2u
#define STEP_FLOOD 3u
#define STEP_DISTANCE 4u
#define STEP_RANGE 5u

#define RANGE_BLOCK 8u

// 흰 화소를 아직 찾지 못했다.
static const float NoSeed = -1.0;

// 줄에서 at 다음 distance번째 화소다. 줄의 양 끝은 이어져 있다.
uint2 StepForward(uint2 at, uint distance) {
    if (Node.words0.x == 0u) {
        const uint moved = at.x + distance;
        return uint2(moved >= Node.pass.x ? moved - Node.pass.x : moved, at.y);
    }

    const uint shifted = at.y + distance;
    return uint2(at.x, shifted >= Node.pass.y ? shifted - Node.pass.y : shifted);
}

// words0은 (방향, 묶음의 크기)다.
float4 ShadeBoxBlocks(uint2 at) {
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (uint index = 0u; index < Node.words0.y; ++index) {
        sum += LoadInput0(StepForward(at, index));
    }

    return sum;
}

// words0은 (방향, 묶음의 크기, 묶음의 수, 남은 화소 수), words1은 (줄 길이 - 반지름, 끝 화소의 몫,
// 배율)이다. 첫째 입력은 묶은 합, 둘째 입력은 원래 그림이다.
float4 ShadeBoxSum(uint2 at) {
    const uint2 first = StepForward(at, Node.words1.x);
    const uint length = Node.words0.x == 0u ? Node.pass.x : Node.pass.y;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (uint block = 0u; block < Node.words0.z; ++block) {
        sum += LoadInput0(StepForward(first, block * Node.words0.y));
    }

    const uint covered = Node.words0.y * Node.words0.z;
    [loop] for (uint index = 0u; index < Node.words0.w; ++index) {
        sum += LoadInput1(StepForward(first, covered + index));
    }

    const float4 before = LoadInput1(StepForward(first, length - 1u));
    const float4 after = LoadInput1(StepForward(first, (covered + Node.words0.w) % length));
    return (sum + (before + after) * asfloat(Node.words1.y)) * asfloat(Node.words1.z);
}

// 반복하는 그림에서 두 자리의 제곱 거리다.
float WrappedSquaredDistance(float2 from, float2 to) {
    const float2 size = float2(Node.pass.xy);
    const float2 direct = abs(from - to);
    const float2 shortest = min(direct, size - direct);
    return dot(shortest, shortest);
}

// words0.x는 뛰는 거리다.
float4 ShadeFlood(uint2 at) {
    const int distance = int(Node.words0.x);
    const int2 size = int2(Node.pass.xy);
    float4 best = float4(NoSeed, NoSeed, 0.0, 1.0);
    float nearest = 1.0e30;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 moved = (int2(at) + int2(x, y) * distance + size * distance) % size;
            const float4 seed = LoadInput0(uint2(moved));
            if (seed.x >= 0.0) {
                const float squared = WrappedSquaredDistance(seed.xy, float2(at));
                if (squared < nearest) {
                    nearest = squared;
                    best = seed;
                }
            }
        }
    }

    return best;
}

// words0은 (원본의 크기, 원본이 색인지)다. 결과는 (최솟값, 최댓값)이다.
float4 ShadeRange(uint2 at) {
    float lowest = 3.0e38;
    float highest = -3.0e38;
    const uint2 first = at * RANGE_BLOCK;
    [loop] for (uint y = 0u; y < RANGE_BLOCK; ++y) {
        [loop] for (uint x = 0u; x < RANGE_BLOCK; ++x) {
            const uint2 source = first + uint2(x, y);
            if (all(source < Node.words0.xy)) {
                const float4 value = LoadInput0(source);
                const float luminance = Luminance(value);
                lowest = min(lowest, Node.words0.z != 0u ? luminance : value.r);
                highest = max(highest, Node.words0.z != 0u ? luminance : value.g);
            }
        }
    }

    return float4(lowest, highest, 0.0, 1.0);
}

float4 ShadeStep(uint kernel, uint2 at) {
    switch (kernel) {
    case STEP_BOX_BLOCKS:
        return ShadeBoxBlocks(at);
    case STEP_BOX_SUM:
        return ShadeBoxSum(at);
    case STEP_SEED:
        return Luminance(LoadInput0(at)) >= asfloat(Node.words0.x) ? float4(float2(at), 0.0, 1.0)
                                                                   : float4(NoSeed, NoSeed, 0.0, 1.0);
    case STEP_FLOOD:
        return ShadeFlood(at);
    case STEP_DISTANCE: {
        // words0.x는 검정이 되는 거리(화소)다.
        const float4 seed = LoadInput0(at);
        const float distance = sqrt(WrappedSquaredDistance(seed.xy, float2(at)));
        return GrayColor(seed.x < 0.0 ? 0.0 : saturate(1.0 - distance / asfloat(Node.words0.x)));
    }
    default:
        return ShadeRange(at);
    }
}
