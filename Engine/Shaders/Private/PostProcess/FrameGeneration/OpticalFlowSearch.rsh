// optical flow 블록 검색의 본문이다(Docs/Design/Renderer 57.5절 FG1b). 진입점이 둘이라 나눴다: 엔진
// CS(OpticalFlowSearch.rsf)와 groupshared 경로를 강제하는 Sandbox 시험(OpticalFlowProbes.rsf — wave 경로와 bit까지
// 같은지 본다).
//
// 사용 예:
//   #include "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowSearch.rsh"
//   [numthreads(64, 1, 1)]
//   void SearchCompute(int2 groupId : SV_GroupID, int groupIndex : SV_GroupIndex, ...) {
//       ComputeOpticalFlowAdvanced(dispatchThreadId, groupThreadId, groupId, groupIndex);
//   }
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Generated/RendererShaders/OpticalFlowConstants.rsh"
#include "/Engine/Generated/RendererShaders/OpticalFlowSearchParameters.rsh"

// 검색의 합·최소는 wave 크기를 가정하지 않는 그룹 연산이다(FidelityFX 헤더의 Rocks 패치가 부른다).
#define GROUP_OPERATION_THREADS 64
#include "/Engine/Private/Common/WaveOperations.rsh"

#define OPTICAL_FLOW_LOAD_LUMA
#define OPTICAL_FLOW_LOAD_PREVIOUS_LUMA
#define OPTICAL_FLOW_LOAD_SCENE_CHANGE
#include "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowCallbacks.rsh"

// 윗 단계에서 늘린 예측이다. 가장 거친 단계는 FFX1이 이 값을 쓰지 않는다.
FfxInt32x2 LoadRwOpticalFlow(FfxInt32x2 position) {
    return LoadOpticalFlowVector(opticalFlowPrediction, position);
}

void StoreOpticalFlow(FfxInt32x2 position, FfxInt32x2 motion) {
    opticalFlowTarget[position] = motion;
}

#include "/ThirdParty/FidelityFXFrameGeneration/opticalflow/ffx_opticalflow_compute_optical_flow_v5.h"
