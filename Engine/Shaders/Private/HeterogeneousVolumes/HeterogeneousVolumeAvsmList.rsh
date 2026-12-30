// 이종 볼륨 AVSM linked list 공용 함수다(Docs/Design/Renderer 47.5e절 HV6b — UE
// HeterogeneousVolumesAdaptiveVolumetricShadowMapUtils.ush AVSM_*LinkedList*·HeterogeneousVolumesLiveShadingShadows.usf
// AddOrReplaceSample·FindSampleIndexWithLowestError). 픽셀 i의 list는 R32Uint 버퍼 원소 2·i·M부터 노드 M개이고, 노드 k는
// (X의 float 비트, (half(τ) << 16) | (prev << 8) | next)다(null 0xFF). CPU 참조는 Renderer/HeterogeneousVolumeAvsm.h다.
//
// 쓰기 함수를 쓰려면 include 전에 정의한다:
//   #define HETEROGENEOUS_VOLUME_AVSM_LIST HeterogeneousVolumeAvsmLinkedListOutput // RWBuffer<uint>(R32Uint)
//
// 사용 예(광선 행진의 첫 표본과 끝맺기):
//   HeterogeneousVolumeAvsmListRef list = HeterogeneousVolumeAvsmMakeListRef(pixelIndex, maxSampleCount);
//   uint prev = HETEROGENEOUS_VOLUME_AVSM_NULL;
//   uint index = 0u;
//   HeterogeneousVolumeAvsmAddSample(list, HeterogeneousVolumeAvsmMakeSample(x, tau), prev, index);
//   HeterogeneousVolumeAvsmFinish(list, HeterogeneousVolumeAvsmMakeSample(lastX, lastTau), prev, index);
#pragma once

#define HETEROGENEOUS_VOLUME_AVSM_NULL 0xFFu
// 노드 수 상한이다(C++ HeterogeneousVolumeAvsmMaxSampleCount — UE GetShadowMaxSampleCount clamp).
#define HETEROGENEOUS_VOLUME_AVSM_MAX_SAMPLES 64u

// 표본 (X = 광선 시작에서 잰 world 거리 cm, τ = 회색 투과율)이다.
struct HeterogeneousVolumeAvsmSample {
    float x;
    float tau;
};

HeterogeneousVolumeAvsmSample HeterogeneousVolumeAvsmMakeSample(float x, float tau) {
    HeterogeneousVolumeAvsmSample sample;
    sample.x = x;
    sample.tau = tau;
    return sample;
}

// 픽셀 하나의 list 자리(버퍼 시작 원소, 노드 수 M)다.
struct HeterogeneousVolumeAvsmListRef {
    uint base;
    uint maxSampleCount;
};

HeterogeneousVolumeAvsmListRef HeterogeneousVolumeAvsmMakeListRef(uint pixelIndex, uint maxSampleCount) {
    HeterogeneousVolumeAvsmListRef list;
    list.base = 2u * pixelIndex * maxSampleCount;
    list.maxSampleCount = maxSampleCount;
    return list;
}

// 노드 번호가 list 안인가다(밖이면 읽기는 (0, 1)·null, 쓰기는 하지 않는다 — CPU 참조와 같다).
bool HeterogeneousVolumeAvsmInList(HeterogeneousVolumeAvsmListRef list, uint index) {
    return index < list.maxSampleCount && index < HETEROGENEOUS_VOLUME_AVSM_MAX_SAMPLES;
}

HeterogeneousVolumeAvsmSample HeterogeneousVolumeAvsmUnpackNode(uint2 node) {
    return HeterogeneousVolumeAvsmMakeSample(asfloat(node.x), f16tof32(node.y >> 16u));
}

uint HeterogeneousVolumeAvsmUnpackPrev(uint2 node) {
    return (node.y >> 8u) & HETEROGENEOUS_VOLUME_AVSM_NULL;
}

uint HeterogeneousVolumeAvsmUnpackNext(uint2 node) {
    return node.y & HETEROGENEOUS_VOLUME_AVSM_NULL;
}

#ifdef HETEROGENEOUS_VOLUME_AVSM_LIST

uint2 HeterogeneousVolumeAvsmLoadNode(HeterogeneousVolumeAvsmListRef list, uint index) {
    if (!HeterogeneousVolumeAvsmInList(list, index)) {
        // (0, 1), prev·next null이다.
        return uint2(0u, 0x3C00FFFFu);
    }

    const uint at = list.base + 2u * index;
    return uint2(HETEROGENEOUS_VOLUME_AVSM_LIST[at], HETEROGENEOUS_VOLUME_AVSM_LIST[at + 1u]);
}

HeterogeneousVolumeAvsmSample HeterogeneousVolumeAvsmNodeSample(HeterogeneousVolumeAvsmListRef list, uint index) {
    return HeterogeneousVolumeAvsmUnpackNode(HeterogeneousVolumeAvsmLoadNode(list, index));
}

uint HeterogeneousVolumeAvsmNodePrev(HeterogeneousVolumeAvsmListRef list, uint index) {
    return HeterogeneousVolumeAvsmUnpackPrev(HeterogeneousVolumeAvsmLoadNode(list, index));
}

uint HeterogeneousVolumeAvsmNodeNext(HeterogeneousVolumeAvsmListRef list, uint index) {
    return HeterogeneousVolumeAvsmUnpackNext(HeterogeneousVolumeAvsmLoadNode(list, index));
}

void HeterogeneousVolumeAvsmSetSample(HeterogeneousVolumeAvsmListRef list, uint index,
                                      HeterogeneousVolumeAvsmSample sample) {
    if (!HeterogeneousVolumeAvsmInList(list, index)) {
        return;
    }

    const uint at = list.base + 2u * index;
    HETEROGENEOUS_VOLUME_AVSM_LIST[at] = asuint(sample.x);
    HETEROGENEOUS_VOLUME_AVSM_LIST[at + 1u] =
        (HETEROGENEOUS_VOLUME_AVSM_LIST[at + 1u] & 0xFFFFu) | (f32tof16(sample.tau) << 16u);
}

void HeterogeneousVolumeAvsmSetPrev(HeterogeneousVolumeAvsmListRef list, uint index, uint prev) {
    if (!HeterogeneousVolumeAvsmInList(list, index)) {
        return;
    }

    const uint at = list.base + 2u * index + 1u;
    HETEROGENEOUS_VOLUME_AVSM_LIST[at] =
        (HETEROGENEOUS_VOLUME_AVSM_LIST[at] & 0xFFFF00FFu) | ((prev & HETEROGENEOUS_VOLUME_AVSM_NULL) << 8u);
}

void HeterogeneousVolumeAvsmSetNext(HeterogeneousVolumeAvsmListRef list, uint index, uint next) {
    if (!HeterogeneousVolumeAvsmInList(list, index)) {
        return;
    }

    const uint at = list.base + 2u * index + 1u;
    HETEROGENEOUS_VOLUME_AVSM_LIST[at] =
        (HETEROGENEOUS_VOLUME_AVSM_LIST[at] & 0xFFFFFF00u) | (next & HETEROGENEOUS_VOLUME_AVSM_NULL);
}

// 노드 index를 빼고 그 자리에 표본을 prevPtr·nextPtr 사이로 넣는다(UE ReplaceSample).
void HeterogeneousVolumeAvsmReplaceSample(HeterogeneousVolumeAvsmListRef list, uint index,
                                          HeterogeneousVolumeAvsmSample sample, uint prevPtr, uint nextPtr) {
    const uint prev = HeterogeneousVolumeAvsmNodePrev(list, index);
    const uint next = HeterogeneousVolumeAvsmNodeNext(list, index);
    HeterogeneousVolumeAvsmSetNext(list, prev, next);
    HeterogeneousVolumeAvsmSetPrev(list, next, prev);
    HeterogeneousVolumeAvsmSetSample(list, index, sample);
    HeterogeneousVolumeAvsmSetPrev(list, index, prevPtr);
    HeterogeneousVolumeAvsmSetNext(list, index, nextPtr);
    HeterogeneousVolumeAvsmSetPrev(list, nextPtr, index);
    HeterogeneousVolumeAvsmSetNext(list, prevPtr, index);
}

// 노드 index = (표본, prev, next = index + 1)이고 prev = index, index += 1이다(UE AVSM_AddSample).
void HeterogeneousVolumeAvsmAddSample(HeterogeneousVolumeAvsmListRef list, HeterogeneousVolumeAvsmSample sample,
                                      inout uint prev, inout uint index) {
    HeterogeneousVolumeAvsmSetSample(list, index, sample);
    HeterogeneousVolumeAvsmSetPrev(list, index, prev);
    HeterogeneousVolumeAvsmSetNext(list, index, index + 1u);
    prev = index;
    index = index + 1u;
}

// 1 ≤ j < M − 1에서 노드 j와 그 prev·next 세 점이 이루는 넓이가 가장 작은 j다(같으면 앞 번호, 없으면 0 — UE
// FindSampleIndexWithLowestError).
uint HeterogeneousVolumeAvsmLowestErrorIndex(HeterogeneousVolumeAvsmListRef list) {
    uint lowestIndex = 0u;
    float lowest = 1.0e6;
    [loop] for (uint index = 1u; index + 1u < list.maxSampleCount; ++index) {
        const HeterogeneousVolumeAvsmSample a =
            HeterogeneousVolumeAvsmNodeSample(list, HeterogeneousVolumeAvsmNodePrev(list, index));
        const HeterogeneousVolumeAvsmSample b = HeterogeneousVolumeAvsmNodeSample(list, index);
        const HeterogeneousVolumeAvsmSample c =
            HeterogeneousVolumeAvsmNodeSample(list, HeterogeneousVolumeAvsmNodeNext(list, index));
        const float error = abs((c.x - a.x) * (c.tau - b.tau) - (c.x - b.x) * (c.tau - a.tau));
        if (error < lowest) {
            lowest = error;
            lowestIndex = index;
        }
    }

    return lowestIndex;
}

// 자리가 남으면 더하고, 다 찼으면 압축 켬은 오차가 가장 작은 노드를 빼 새 표본을 끝에 잇고 압축 끔은 마지막
// 자리를 덮는다(UE AddOrReplaceSample — 47.5e절).
void HeterogeneousVolumeAvsmAddOrReplaceSample(HeterogeneousVolumeAvsmListRef list,
                                               HeterogeneousVolumeAvsmSample sample, bool compression,
                                               inout uint prev, inout uint index) {
    const uint last = list.maxSampleCount - 1u;
    if (index < last) {
        HeterogeneousVolumeAvsmAddSample(list, sample, prev, index);
        return;
    }

    if (compression) {
        // 가짜 표본을 마지막 자리에 두고 오차를 잰다(UE 그대로).
        HeterogeneousVolumeAvsmSetSample(list, last, sample);
        HeterogeneousVolumeAvsmSetNext(list, prev, last);
        HeterogeneousVolumeAvsmSetPrev(list, last, prev);
        const uint lowest = HeterogeneousVolumeAvsmLowestErrorIndex(list);
        if (lowest > 0u) {
            if (lowest == prev) {
                HeterogeneousVolumeAvsmSetSample(list, prev, sample);
            } else {
                HeterogeneousVolumeAvsmReplaceSample(list, lowest, sample, prev, last);
            }

            prev = lowest;
        }

        return;
    }

    HeterogeneousVolumeAvsmSetSample(list, last, sample);
    HeterogeneousVolumeAvsmSetPrev(list, last, prev);
    prev = last;
}

// 끝맺기다: 앞 노드가 있으면 그 next = index, 노드 index = (마지막 표본, prev, null)이다.
void HeterogeneousVolumeAvsmFinish(HeterogeneousVolumeAvsmListRef list, HeterogeneousVolumeAvsmSample last,
                                   uint prev, uint index) {
    if (prev != HETEROGENEOUS_VOLUME_AVSM_NULL) {
        HeterogeneousVolumeAvsmSetNext(list, prev, index);
    }

    HeterogeneousVolumeAvsmSetSample(list, index, last);
    HeterogeneousVolumeAvsmSetPrev(list, index, prev);
    HeterogeneousVolumeAvsmSetNext(list, index, HETEROGENEOUS_VOLUME_AVSM_NULL);
}

// 빈 list(노드 0 = (0, 1), prev·next null)다.
void HeterogeneousVolumeAvsmEmpty(HeterogeneousVolumeAvsmListRef list) {
    HeterogeneousVolumeAvsmSetSample(list, 0u, HeterogeneousVolumeAvsmMakeSample(0.0, 1.0));
    HeterogeneousVolumeAvsmSetPrev(list, 0u, HETEROGENEOUS_VOLUME_AVSM_NULL);
    HeterogeneousVolumeAvsmSetNext(list, 0u, HETEROGENEOUS_VOLUME_AVSM_NULL);
}

#endif
