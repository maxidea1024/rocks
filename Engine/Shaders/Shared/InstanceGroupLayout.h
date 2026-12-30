// 인스턴스 묶음 버퍼 둘의 배치다(Docs/Design/Renderer 55.4절). HLSL(InstanceGroupRead.rsh)과 C++
// 업로드(Renderer GpuInstanceGroups)가 같은 번호를 쓴다. 배치를 바꾸면 55.4절
// 테이블·셰이더·업로드를 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_INSTANCE_GROUP_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_INSTANCE_GROUP_CONSTANT inline constexpr rocks::uint32
#endif

// 묶음 하나의 float4 수다(InstanceGroupData). 정수는 2^24보다 작은 float로 담는다.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupFloat4Count = 11;
// fade 시작 거리(cm), fade 기울기(1 ÷ cm, 0이면 fade하지 않음), 최소 그리기 거리의 제곱, 끝 거리의
// 제곱(cm², 0이면 없음). 거리 배율을 곱한 값이다.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupDistanceFloat4 = 0;
// 첫 GPU 행, custom data의 첫 원소(InstanceCustomData의 float4 번호), custom float 수, 예약.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupRowsFloat4 = 1;
// 모든 인스턴스를 감싼 primitive local 상자의 중심(xyz)과 구 반지름.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupBoundsCenterFloat4 = 2;
// primitive의 local → 상대 world 행렬 열 셋이다. 상위는 GPU Scene 항목의 현재 위치 상위다.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupMatrixFloat4 = 3;
// 상자의 반 크기(xyz).
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupBoundsExtentFloat4 = 6;
// 이전 프레임 primitive 행렬의 위치 상위(xyz)와 열 셋이다.
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupPreviousPositionFloat4 = 7;
ROCKS_INSTANCE_GROUP_CONSTANT InstanceGroupPreviousMatrixFloat4 = 8;

ROCKS_SHADER_STATIC_ASSERT(InstanceGroupPreviousMatrixFloat4 + 3 == InstanceGroupFloat4Count,
                           "the instance group layout must end with the previous matrix columns");

#undef ROCKS_INSTANCE_GROUP_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
