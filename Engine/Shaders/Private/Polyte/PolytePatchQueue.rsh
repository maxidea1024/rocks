// compute로 그릴 patch의 대기열에 넣고 카운터를 더한다(Docs/Design/Polyte 13.4.7절과 13.7.1절, UE WorkQueue.ush). 버퍼
// polytePatchSplit의 배치는 Shared/PolyteMaterialRasterLayout.h다. 먼저 RWByteAddressBuffer polytePatchSplit을 선언한다.
//
// 그룹의 32개 스레드가 모두 함께 부른다. 더하는 것은 그룹마다 한 번이다.
#pragma once

#include "/Engine/Shared/PolyteMaterialRasterLayout.h"

// 스레드마다의 value를 모두 더한다.
void AddPolytePatchCount(uint counter, uint value) {
    const uint sum = WaveActiveSum(value);
    if (WaveIsFirstLane() && sum != 0u) {
        polytePatchSplit.InterlockedAdd(counter * 4u, sum);
    }
}

// isTaken인 스레드마다 다음 자리 하나를 준다. 나머지 스레드의 값은 뜻이 없다. 자리가 없어도 센다.
uint TakePolytePatchPlace(uint counter, bool isTaken) {
    const uint count = WaveActiveCountBits(isTaken);
    uint first = 0u;
    if (WaveIsFirstLane() && count != 0u) {
        polytePatchSplit.InterlockedAdd(counter * 4u, count, first);
    }

    return WaveReadLaneFirst(first) + WavePrefixCountBits(isTaken);
}

// isPushed인 스레드의 patch(바탕 삼각형, 꼭짓점 셋)를 대기열에 넣는다. 자리가 없으면 버린다.
void PushPolytePatches(bool isPushed, uint4 patchWords) {
    const uint at = TakePolytePatchPlace(PolytePatchSplitQueued, isPushed);
    if (isPushed && at < PolytePatchQueueCapacity) {
        polytePatchSplit.Store4((PolytePatchQueueStart + at * PolyteQueuedPatchWords) * 4u, patchWords);
    }
}
