// Plume GPU 시뮬레이션 kernel의 바인딩·상수·행 저장이다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.3절, 08.25-Pu9GpuPlan.ko.md 8.25.4절). HLSL 백엔드가 낸 원문이
// 아래 정의를 먼저 내고 이 파일을 include한다.
//   PLUME_FLOAT_COMPONENTS·PLUME_INT_COMPONENTS·PLUME_HALF_COMPONENTS  데이터셋 0 성분 수
//   PLUME_SPAWN_UNIFORM_SLOTS·PLUME_UPDATE_UNIFORM_SLOTS             두 IR의 uniform slot 수
//   PLUME_NO_COMPACTION  두 IR의 남김 mask가 모두 상수 참이면 1(행 i에 바로 씀)
//   PLUME_USES_IDS       영속 ID를 쓰면 1
//   PLUME_USES_PORTS     포트 GPU 함수를 부르면 1(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.3절)
//   PLUME_PORT_WORDS     포트 word 수(포트 구역 크기)
// 시뮬레이션 단계가 있는 원문(08.32-Pu10aSimulationStages.ko.md 8.32.7절)은 퍼뮤테이션마다 더 정한다
// (없으면 0 — 단계 없는 원문).
//   PLUME_SIMULATION_STAGE     퍼뮤테이션 번호(0 생성·갱신, n 단계 n — 컴파일 환경이 줌)
//   PLUME_PARTICLE_PARTIAL     단계가 부분 쓰기면 1(입력을 쓰기 버퍼에서 읽음)
//   PLUME_STAGE_UNIFORM_SLOTS  단계 IR의 uniform slot 수
//   PLUME_THREAD_GROUP_X·Y·Z   단계 퍼뮤테이션의 thread 묶음 크기(컴파일 환경이 단계 결과 정보로 줌)
//
// 버퍼 배치(GLES 한도 — 저장 버퍼 4·compute uniform 128 벡터 — 안, PUD478): 읽기는 typed
// Buffer<uint> 셋(이전 데이터·uniform·free ID), 쓰기는 raw UAV 셋(이번 데이터·인스턴스 수·ID 표).
// 데이터는 float·int·half 구역이 한 버퍼에 있고 성분 c·행 r의 word = 구역 시작 + c × stride + r이다.
// half는 word 하나에 하나(아래 16 bit가 binary16)다(PUD476). 값은 모두 32 bit uint bit다
// (PlumeVmOps.rsh와 같음).
//
// 사용 예(백엔드가 낸 원문의 엔트리):
//   [numthreads(PLUME_THREAD_GROUP_SIZE, 1, 1)]
//   void PlumeSimulateMain(uint i : SV_DispatchThreadID, uint g : SV_GroupIndex) {
//       const uint spawnStart = PlumeReadInstanceCount();
//       const uint spawnEnd = PlumeSpawnEnd(spawnStart);
//       PlumeRow row = PlumeEmptyRow();
//       if (i < spawnStart) { PlumeUpdate(i, spawnStart, row); }
//       else if (i < spawnEnd) { PlumeSpawn(i - spawnStart, PlumeFindSpawnInfo(i - spawnStart), row); }
//       PlumeCompactAndStore(i, g, spawnEnd, row);
//   }
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"

#if !defined(PLUME_FLOAT_COMPONENTS) || !defined(PLUME_INT_COMPONENTS) || \
    !defined(PLUME_HALF_COMPONENTS) || !defined(PLUME_SPAWN_UNIFORM_SLOTS) || \
    !defined(PLUME_UPDATE_UNIFORM_SLOTS) || !defined(PLUME_NO_COMPACTION) || \
    !defined(PLUME_USES_IDS) || !defined(PLUME_USES_PORTS) || !defined(PLUME_PORT_WORDS)
#error "Plume kernel definitions must precede PlumeSimulation.rsh"
#endif

#ifndef PLUME_SIMULATION_STAGE
#define PLUME_SIMULATION_STAGE 0
#endif
#ifndef PLUME_PARTICLE_PARTIAL
#define PLUME_PARTICLE_PARTIAL 0
#endif
#ifndef PLUME_STAGE_UNIFORM_SLOTS
#define PLUME_STAGE_UNIFORM_SLOTS 0
#endif
#if PLUME_SIMULATION_STAGE != 0 && (!defined(PLUME_THREAD_GROUP_X) || \
                                    !defined(PLUME_THREAD_GROUP_Y) || !defined(PLUME_THREAD_GROUP_Z))
#error "Plume simulation stage permutations need PLUME_THREAD_GROUP_X, _Y and _Z"
#endif

// thread 묶음 크기다(UE NiagaraComputeMaxThreadGroupSize).
#define PLUME_THREAD_GROUP_SIZE 64
// 생성 정보 칸 수다(UE NIAGARA_MAX_GPU_SPAWN_INFOS).
#define PLUME_MAX_SPAWN_INFOS 8
#define PLUME_COMPONENTS (PLUME_FLOAT_COMPONENTS + PLUME_INT_COMPONENTS + PLUME_HALF_COMPONENTS)

// ID 칸이 비었다는 표지(UpdateId가 없는 행)이자 ID 표의 빈 칸 값(−1)이다.
static const uint PlumeNoId = 0xFFFFFFFFu;

#if !PLUME_PARTICLE_PARTIAL
// 부분 쓰기 단계는 입력을 쓰기 버퍼에서 읽는다(같은 자원을 SRV·UAV로 함께 바인딩할 수 없음 — UE
// NIAGARA_PARTICLE_PARTIAL_ENABLED).
Buffer<uint> PlumeInputData;
#endif
Buffer<uint> PlumeUniformWords;
RWByteAddressBuffer PlumeOutputData;
RWByteAddressBuffer PlumeInstanceCounts;
#if PLUME_USES_IDS
Buffer<uint> PlumeFreeIds;
RWByteAddressBuffer PlumeIdToIndex;
#endif
#if PLUME_USES_PORTS
// 이 dispatch가 쓰는 포트의 큰 값(커브 LUT 등)을 이은 버퍼다(8.28.3절 — PUD483).
Buffer<uint> PlumePortData;
#endif

// 값은 PU9c가 채운다(C++ 쪽 struct가 static_assert로 이 배치를 맞춤 — 16 byte 규칙).
cbuffer PlumeSimulationConstants {
    // 이번 tick 생성 수(CPU 값)와 데이터 버퍼 용량(행)이다.
    uint PlumeSpawnCount;
    uint PlumeCapacity;
    uint PlumeInputStride;
    uint PlumeOutputStride;
    uint PlumeInputFloatStart;
    uint PlumeInputIntStart;
    uint PlumeInputHalfStart;
    uint PlumeOutputFloatStart;
    uint PlumeOutputIntStart;
    uint PlumeOutputHalfStart;
    // 인스턴스 수 버퍼의 word 번호(이전 수 읽기·이번 수 쓰기)다.
    uint PlumeReadCountSlot;
    uint PlumeWriteCountSlot;
    uint PlumeFreeIdStart;
    // acquire tag(CPU ++TickCount 뒤 값 — 8.18절)다.
    uint PlumeTickTag;
    // 갱신 실행 seed의 H(seed)다(7.13절).
    uint PlumeUpdateSeedHash;
    uint PlumeTotalSpawnedBase;
    uint PlumeSpawnUniformStart;
    uint PlumeUpdateUniformStart;
    // uniform word 버퍼 안 포트 구역 시작이다(포트가 없으면 0).
    uint PlumePortWordStart;
    uint PlumeConstantsReserved1;
    // 생성 정보 칸 k의 시작 행(k = 0은 0, 쓰지 않는 칸은 0xFFFFFFFF)이다.
    uint4 PlumeSpawnInfoStarts[PLUME_MAX_SPAWN_INFOS / 4];
    // 칸 k: x = SpawnInterval float bit, y = InterpStartDt float bit, z = SpawnGroup, w = H(seed).
    uint4 PlumeSpawnInfoParams[PLUME_MAX_SPAWN_INFOS];
#if PLUME_SIMULATION_STAGE != 0
    // 단계 dispatch 값(8.32.7절): x 단계 uniform 시작, y 반복 번호 | 반복 수 << 16, z 묶음 번호 |
    // 묶음 수 << 16, w 0.
    uint4 PlumeStageInfo;
    // thread 공간 경계(xyz — NumGroups면 묶음 수 × 묶음 크기), w 0.
    uint4 PlumeStageBounds;
    // 선형 번호 배수(x는 y 배수 = 띄운 X thread 수, y는 z 배수), zw 0.
    uint4 PlumeStageLinear;
#endif
};

// 생성 thread가 고른 생성 정보다(8.25.4절). 값은 bit 그대로다.
struct PlumeSpawnInfo {
    uint execIndex;
    uint executionCount;
    uint spawnInterval;
    uint interpStartDt;
    uint spawnGroup;
    uint totalSpawnedParticles;
    uint seedHash;
};

// 함수가 모은 한 행의 결과다(PUD477). values는 float 성분, int 성분, half 성분(float bit — 저장 때
// binary16으로 바꿈) 순서다.
struct PlumeRow {
#if PLUME_COMPONENTS > 0
    uint values[PLUME_COMPONENTS];
#endif
    // 남김 mask(bit 31 — 7.12절 acquireindex)다.
    uint keep;
    // UpdateId 값(없으면 PlumeNoId)이다.
    uint id;
};

PlumeRow PlumeEmptyRow() {
    PlumeRow row;
#if PLUME_COMPONENTS > 0
    [unroll] for (uint c = 0; c < PLUME_COMPONENTS; ++c) {
        row.values[c] = 0u;
    }
#endif
    row.keep = 0u;
    row.id = PlumeNoId;
    return row;
}

uint PlumeSpawnInfoStart(uint k) {
    return PlumeSpawnInfoStarts[k >> 2][k & 3u];
}

// 생성 thread e(0부터)의 생성 정보 칸을 고른다(UE SetupExecIndexAndSpawnInfoForGPU).
PlumeSpawnInfo PlumeFindSpawnInfo(uint e) {
    uint k = 0u;
    [unroll] for (uint slot = 1u; slot < PLUME_MAX_SPAWN_INFOS; ++slot) {
        k += PlumeSpawnInfoStart(slot) <= e ? 1u : 0u;
    }

    const uint start = PlumeSpawnInfoStart(k);
    const uint next = k + 1u < PLUME_MAX_SPAWN_INFOS ? PlumeSpawnInfoStart(k + 1u) : PlumeNoId;
    const uint end = next < PlumeSpawnCount ? next : PlumeSpawnCount;
    const uint4 params = PlumeSpawnInfoParams[k];
    PlumeSpawnInfo info;
    info.execIndex = e - start;
    info.executionCount = end - start;
    info.spawnInterval = params.x;
    info.interpStartDt = params.y;
    info.spawnGroup = params.z;
    info.totalSpawnedParticles = PlumeTotalSpawnedBase + start;
    info.seedHash = params.w;
    return info;
}

// 이전 인스턴스 수(GPU 버퍼 — readback을 기다리지 않음, 8.25 PU9c)다.
uint PlumeReadInstanceCount() {
    return PlumeInstanceCounts.Load(PlumeReadCountSlot * 4u);
}

uint PlumeSpawnEnd(uint spawnStart) {
    const uint wanted = spawnStart + PlumeSpawnCount;
    return wanted < PlumeCapacity ? wanted : PlumeCapacity;
}

uint PlumeSpawnUniform(uint slot) {
    return PlumeUniformWords[PlumeSpawnUniformStart + slot];
}

uint PlumeUpdateUniform(uint slot) {
    return PlumeUniformWords[PlumeUpdateUniformStart + slot];
}

#if PLUME_USES_PORTS
// 포트 word index(포트 base + k)다.
uint PlumePortWord(uint index) {
    return PlumeUniformWords[PlumePortWordStart + index];
}

// 포트 데이터 칸이다(번호는 포트 word에 적힌 시작 + k).
uint PlumePortDatum(uint index) {
    return PlumePortData[index];
}
#endif

#if PLUME_PARTICLE_PARTIAL
// 부분 쓰기 단계: 입력은 같은 행의 쓰기 버퍼 값이다(출력 시작·stride).
uint PlumeInputFloat(uint component, uint row) {
    return PlumeOutputData.Load((PlumeOutputFloatStart + component * PlumeOutputStride + row) * 4u);
}

uint PlumeInputInt(uint component, uint row) {
    return PlumeOutputData.Load((PlumeOutputIntStart + component * PlumeOutputStride + row) * 4u);
}

uint PlumeInputHalf(uint component, uint row) {
    const uint word =
        PlumeOutputData.Load((PlumeOutputHalfStart + component * PlumeOutputStride + row) * 4u);
    return asuint(DecodeHalf(word & 0xFFFFu));
}
#else
uint PlumeInputFloat(uint component, uint row) {
    return PlumeInputData[PlumeInputFloatStart + component * PlumeInputStride + row];
}

uint PlumeInputInt(uint component, uint row) {
    return PlumeInputData[PlumeInputIntStart + component * PlumeInputStride + row];
}

// binary16 → float 정확 변환(7.12절 inputdata_half)이다.
uint PlumeInputHalf(uint component, uint row) {
    const uint word = PlumeInputData[PlumeInputHalfStart + component * PlumeInputStride + row];
    return asuint(DecodeHalf(word & 0xFFFFu));
}
#endif

#if PLUME_USES_IDS
// 생성 thread e의 영속 ID와 tag다(UE AcquireID — FreeIDList[thread − spawnStart]).
void PlumeAcquireId(uint e, out uint index, out uint tag) {
    index = PlumeFreeIds[PlumeFreeIdStart + e];
    tag = PlumeTickTag;
}
#endif

void PlumeStoreRow(uint output, PlumeRow row) {
#if PLUME_FLOAT_COMPONENTS > 0
    [unroll] for (uint f = 0; f < PLUME_FLOAT_COMPONENTS; ++f) {
        PlumeOutputData.Store((PlumeOutputFloatStart + f * PlumeOutputStride + output) * 4u,
                              row.values[f]);
    }
#endif
#if PLUME_INT_COMPONENTS > 0
    [unroll] for (uint n = 0; n < PLUME_INT_COMPONENTS; ++n) {
        PlumeOutputData.Store((PlumeOutputIntStart + n * PlumeOutputStride + output) * 4u,
                              row.values[PLUME_FLOAT_COMPONENTS + n]);
    }
#endif
#if PLUME_HALF_COMPONENTS > 0
    [unroll] for (uint h = 0; h < PLUME_HALF_COMPONENTS; ++h) {
        const uint value = row.values[PLUME_FLOAT_COMPONENTS + PLUME_INT_COMPONENTS + h];
        PlumeOutputData.Store((PlumeOutputHalfStart + h * PlumeOutputStride + output) * 4u,
                              EncodeHalf(asfloat(value)));
    }
#endif
#if PLUME_USES_IDS
    // 남은 행의 ID 칸에 출력 행을 쓴다. 지워진 행의 ID는 표가 −1로 남아 PU9c의 free ID 계산이 줍는다.
    if (row.id != PlumeNoId) {
        PlumeIdToIndex.Store(row.id * 4u, output);
    }
#endif
}

#if PLUME_SIMULATION_STAGE != 0
// 단계 uniform slot 값이다(단계 uniform 시작 + slot).
uint PlumeStageUniform(uint slot) {
    return PlumeUniformWords[PlumeStageInfo.x + slot];
}

// 단계 반복 정보 thread 값 넷이다(8.32.7절 — 반복·묶음 수는 32767 이하라 16 bit).
uint PlumeStageIterationIndex() {
    return PlumeStageInfo.y & 0xFFFFu;
}

uint PlumeStageNumIterations() {
    return PlumeStageInfo.y >> 16;
}

uint PlumeStageLoopIndex() {
    return PlumeStageInfo.z & 0xFFFFu;
}

uint PlumeStageNumLoops() {
    return PlumeStageInfo.z >> 16;
}

// 부분 쓰기 단계의 성분 하나 저장이다(백엔드가 성분 종류마다 부른다).
#if PLUME_FLOAT_COMPONENTS > 0
void PlumeStoreFloat(uint component, uint output, uint value) {
    PlumeOutputData.Store((PlumeOutputFloatStart + component * PlumeOutputStride + output) * 4u,
                          value);
}
#endif

#if PLUME_INT_COMPONENTS > 0
void PlumeStoreInt(uint component, uint output, uint value) {
    PlumeOutputData.Store((PlumeOutputIntStart + component * PlumeOutputStride + output) * 4u,
                          value);
}
#endif

#if PLUME_HALF_COMPONENTS > 0
void PlumeStoreHalf(uint component, uint output, uint value) {
    PlumeOutputData.Store((PlumeOutputHalfStart + component * PlumeOutputStride + output) * 4u,
                          EncodeHalf(asfloat(value)));
}
#endif

// 죽이는 단계에서 버린 행(i < end, 남김 mask 거짓)의 ID 칸을 −1로 지운다(8.32.6절 — 남는 행은
// PlumeStoreRow가 새 행을 쓴다. 단계 앞에서 표를 지우지 않으므로 버린 행이 자기 칸을 지운다).
void PlumeClearDroppedId(uint i, uint end, PlumeRow row) {
#if PLUME_USES_IDS
    if (i < end && (row.keep & 0x80000000u) == 0u && row.id != PlumeNoId) {
        PlumeIdToIndex.Store(row.id * 4u, PlumeNoId);
    }
#endif
}
#endif

#if !PLUME_NO_COMPACTION
groupshared uint PlumeGroupKeepCount;
groupshared uint PlumeGroupOutputStart;
#endif

// 모든 thread가 분기 밖에서 한 번 부른다(PUD477). 압축은 묶음 안 groupshared 누적 + 묶음마다 원자
// 더하기 한 번이다(PUD474 — 출력 순서는 보장하지 않음). 쓰기 수 slot은 PU9c가 미리 0으로 지운다.
void PlumeCompactAndStore(uint i, uint g, uint spawnEnd, PlumeRow row) {
#if PLUME_NO_COMPACTION
    if (i < spawnEnd) {
        PlumeStoreRow(i, row);
    }

    if (i == 0u) {
        PlumeInstanceCounts.Store(PlumeWriteCountSlot * 4u, spawnEnd);
    }
#else
    if (g == 0u) {
        PlumeGroupKeepCount = 0u;
    }

    GroupMemoryBarrierWithGroupSync();
    const bool keep = i < spawnEnd && (row.keep & 0x80000000u) != 0u;
    uint local = 0u;
    if (keep) {
        InterlockedAdd(PlumeGroupKeepCount, 1u, local);
    }

    GroupMemoryBarrierWithGroupSync();
    if (g == 0u) {
        uint start = 0u;
        PlumeInstanceCounts.InterlockedAdd(PlumeWriteCountSlot * 4u, PlumeGroupKeepCount, start);
        PlumeGroupOutputStart = start;
    }

    GroupMemoryBarrierWithGroupSync();
    if (keep) {
        PlumeStoreRow(PlumeGroupOutputStart + local, row);
    }
#endif
}
