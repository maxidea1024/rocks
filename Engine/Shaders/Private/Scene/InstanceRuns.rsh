// 이어진 인스턴스의 구간을 thread마다 인스턴스 하나로 편다(Docs/Design/VirtualShadows 14.5절, UE
// InstanceCullingLoadBalancer.ush). 배치는 Shared/InstanceRunLayout.h다.
//
// numthreads(64, 1, 1)인 CS가 묶음마다 group 하나로 돈다. 안에서 group을 기다리므로 CS의 첫머리에서, 모든 thread가
// 한 번 부른다.
//
// 사용 예:
//   const InstanceRunThread found = ExpandInstanceRuns(inputs, batchCount, 0u, firstRunWord, groupNumber, groupIndex);
//   if (found.valid) { ... found.row, found.payload, found.mask ... }
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/InstanceRunLayout.h"

// thread 하나가 맡은 인스턴스다.
struct InstanceRunThread {
    // 거짓이면 이 thread의 몫이 없다.
    bool valid;
    // GPU Scene의 행이다.
    uint row;
    uint payload;
    uint mask;
};

groupshared uint instanceRunOfThread[InstanceRunBatchSize];
groupshared uint3 instanceRunWords[InstanceRunBatchSize];

// 앞선 자리의 최댓값을 back만큼 떨어진 곳에서 가져온다.
void SpreadInstanceRunMax(uint thread, uint back, inout uint found) {
    if (thread >= back) {
        found = max(found, instanceRunOfThread[thread - back]);
    }

    GroupMemoryBarrierWithGroupSync();
    if (thread >= back) {
        instanceRunOfThread[thread] = found;
    }

    GroupMemoryBarrierWithGroupSync();
}

// 구간에서 묶음의 thread번째 인스턴스다. 구간이 그 인스턴스를 갖지 않으면 valid가 거짓이다.
InstanceRunThread ReadInstanceRun(uint3 words, uint thread) {
    const uint local = thread - (words.y & InstanceRunPrefixMask);
    InstanceRunThread found;
    found.valid = local < (words.x & InstanceRunCountMask);
    found.row = (words.x >> InstanceRunCountBits) + local;
    found.payload = words.y >> InstanceRunPrefixBits;
    found.mask = words.z;
    return found;
}

// data에서 묶음은 firstBatchWord, 구간은 firstRunWord부터 있다. batch는 group의 번호이고 thread는 group 안의 번호다.
InstanceRunThread ExpandInstanceRuns(ByteAddressBuffer data, uint batchCount, uint firstBatchWord, uint firstRunWord,
                                     uint batch, uint thread) {
    InstanceRunThread found;
    found.valid = false;
    found.row = 0u;
    found.payload = 0u;
    found.mask = 0u;
    // dispatch를 두 축으로 감싸면 묶음보다 많은 group이 돈다. group을 기다리는 곳이 갈림 밖으로 나가지 않게 중간에 돌아가지
    // 않는다.
    if (batch < batchCount) {
        const uint batchWord = data.Load((firstBatchWord + batch) * 4u);
        const uint count = batchWord & InstanceRunCountMask;
        const uint first = firstRunWord + (batchWord >> InstanceRunCountBits) * InstanceRunWords;
        if (count == InstanceRunBatchSize) {
            // 모두 인스턴스 하나짜리 구간이다.
            found = ReadInstanceRun(data.Load3((first + thread * InstanceRunWords) * 4u), thread);
        } else {
            instanceRunOfThread[thread] = 0u;
            GroupMemoryBarrierWithGroupSync();
            if (thread < count) {
                const uint3 words = data.Load3((first + thread * InstanceRunWords) * 4u);
                instanceRunWords[thread] = words;
                // 구간이 시작하는 자리에 그 번호를 적는다. 구간은 비지 않으므로 자리가 겹치지 않는다.
                instanceRunOfThread[words.y & InstanceRunPrefixMask] = thread;
            }

            GroupMemoryBarrierWithGroupSync();
            uint run = 0u;
            if (count < 4u) {
                [loop] for (uint index = 1u; index < count; ++index) {
                    if (thread >= (instanceRunWords[index].y & InstanceRunPrefixMask)) {
                        run = index;
                    }
                }
            } else {
                run = instanceRunOfThread[thread];
                GroupMemoryBarrierWithGroupSync();
                SpreadInstanceRunMax(thread, 1u, run);
                SpreadInstanceRunMax(thread, 2u, run);
                SpreadInstanceRunMax(thread, 4u, run);
                SpreadInstanceRunMax(thread, 8u, run);
                SpreadInstanceRunMax(thread, 16u, run);
                SpreadInstanceRunMax(thread, 32u, run);
            }

            found = ReadInstanceRun(instanceRunWords[run], thread);
        }
    }

    return found;
}
