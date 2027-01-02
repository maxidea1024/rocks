// 고르지 않은 일을 웨이브 안에서 고르게 나눈다(Docs/Design/Polyte 13.6절 PYD104, UE WorkDistribution.ush의
// DistributeWork). CS 전용이다.
//
// 스레드마다 만들 일의 수가 다르면(예: 삼각형마다 나눈 조각의 수) 많은 스레드 하나를 나머지가 기다린다. 이
// 함수는 모든 스레드의 일을 한 줄로 세워, 한 번에 32개씩 스레드마다 하나씩 준다.
//
// 그룹은 32개 스레드이고 웨이브 크기도 32라서 그룹 하나가 웨이브 하나다. 스레드의 번호는 SV_GroupIndex가 아니라
// WaveGetLaneIndex()로 센다. 그래서 둘의 순서가 같다고 가정하지 않는다(UE는 가정한다).
//
// 쓰는 규칙:
// - 셰이더 타입의 requiredFeatures에 ShaderFeatureCompute | ShaderFeatureWaveOperations | ShaderFeatureWaveSize32를
//   적는다. 엔트리는 ROCKS_WAVE_SIZE_32와 [numthreads(32, 1, 1)]이다.
// - 그룹의 모든 스레드가 균일한 흐름에서 함께 부른다(함수 안에 barrier가 있다). 일이 없는 스레드도 itemCount 0으로
//   부른다.
// - TaskType은 메서드 둘을 가진다.
//   - TaskType CreateChild(uint sourceLane): sourceLane 스레드의 일을 받은 사본을 만든다. 일이 없는 스레드도
//     부르므로 sourceLane은 늘 0–31이다. 준 스레드의 값은 groupshared로 주고받는다. DistributeWork를 부르기 전에
//     적은 값은 여기서 보인다.
//   - void RunChild(TaskType parent, bool isActive, uint item): 일 하나를 한다. item은 준 스레드 안의 차례(0부터)다.
//     isActive가 거짓이면 받은 일이 없다. 웨이브 연산과 barrier는 isActive와 관계없이 부른다. parent는 부른
//     스레드의 원래 일이다.
// - 다른 스레드의 값을 WaveReadLaneAt으로 읽지 않는다. 스레드마다 다른 번호를 주면 시험에 쓰는 WARP 1.0.23이 여덟
//   칸의 경계를 넘을 때 틀린 값을 준다(Troubleshooting 7.123).
// - 한 번에 도는 일의 수의 합은 2^31보다 작아야 한다.
//
// 사용 예:
//   groupshared uint DrawTriangles[32];
//   struct DrawTask {
//       uint triangleIndex;
//       DrawTask CreateChild(uint sourceLane) {
//           DrawTask child;
//           child.triangleIndex = DrawTriangles[sourceLane];
//           return child;
//       }
//       void RunChild(DrawTask parent, bool isActive, uint item) {
//           if (isActive) { DrawPiece(triangleIndex, item); }
//       }
//   };
//   ROCKS_WAVE_SIZE_32
//   [numthreads(32, 1, 1)]
//   void DrawCompute(...) {
//       DrawTask task = ...;
//       DrawTriangles[WaveGetLaneIndex()] = task.triangleIndex;
//       DistributeWork(task, pieceCount);
//   }
#pragma once

#if !defined(ROCKS_COMPUTE_SHADER)
#error "WorkDistribution.rsh is a compute-only API (include it from a compute shader)"
#endif

#if !defined(ROCKS_WAVE_SIZE_32)
#error "WorkDistribution.rsh needs ShaderFeatureWaveOperations and ShaderFeatureWaveSize32 in the shader type"
#endif

// 그룹과 웨이브의 스레드 수다.
static const uint WorkDistributionLanes = 32u;

// 일을 준 스레드만 차례로 모은 줄이다. 스레드의 번호와 그 스레드의 일이 끝나는 자리를 적는다.
groupshared uint WorkDistributionSources[WorkDistributionLanes];
groupshared uint WorkDistributionEnds[WorkDistributionLanes];
// "이 스레드가 맡은 일이 준 쪽의 마지막 일"이라는 표시다.
groupshared uint WorkDistributionMarks[WorkDistributionLanes];

template <typename TaskType>
void DistributeWork(TaskType task, uint itemCount) {
    const uint lane = WaveGetLaneIndex();
    const uint totalItems = WaveActiveSum(itemCount);
    const bool hasItems = itemCount != 0u;
    const uint sourceCount = WaveActiveCountBits(hasItems);
    const uint ownSlot = WavePrefixCountBits(hasItems);
    const uint ownEnd = WavePrefixSum(itemCount) + itemCount;
    if (hasItems) {
        WorkDistributionSources[ownSlot] = lane;
        WorkDistributionEnds[ownSlot] = ownEnd;
    }

    uint sourceHead = 0u;
    for (uint itemHead = 0u; itemHead < totalItems; itemHead += WorkDistributionLanes) {
        WorkDistributionMarks[lane] = 0u;
        GroupMemoryBarrierWithGroupSync();
        if (lane < sourceCount) {
            // 이미 지나간 것은 부호 없는 뺄셈이 아주 큰 수가 되어 빠진다.
            const uint lastItem = WorkDistributionEnds[lane] - itemHead - 1u;
            if (lastItem < WorkDistributionLanes) {
                WorkDistributionMarks[lastItem] = 1u;
            }
        }

        GroupMemoryBarrierWithGroupSync();
        const bool isLast = WorkDistributionMarks[lane] != 0u;
        const bool isActive = itemHead + lane < totalItems;
        // 받은 일이 없는 스레드도 있는 스레드를 가리킨다.
        const uint slot = isActive ? sourceHead + WavePrefixCountBits(isLast) : 0u;
        const uint firstItem = slot != 0u ? WorkDistributionEnds[slot - 1u] : 0u;
        TaskType child = task.CreateChild(WorkDistributionSources[slot]);
        child.RunChild(task, isActive, itemHead + lane - firstItem);
        sourceHead += WaveActiveCountBits(isLast);
        // 다음 번에 표시를 지우기 전에 모든 스레드가 읽기를 마친다.
        GroupMemoryBarrierWithGroupSync();
    }
}
