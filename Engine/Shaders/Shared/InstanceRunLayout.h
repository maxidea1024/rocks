// 이어진 인스턴스의 구간을 올리는 목록의 배치다(Docs/Design/VirtualShadows 14.3절, UE
// InstanceCullingLoadBalancer). C++(Renderer InstanceRunBatcher)와 셰이더(Scene/InstanceRuns.rsh)가
// 함께 쓴다.
//
// 구간: GPU Scene의 첫 행과 인스턴스 수, payload와 묶음에서 앞선 인스턴스 수, mask의 word 셋이다.
// payload와 mask의 뜻은 쓰는 쪽이 정한다.
// 묶음: 첫 구간의 번호와 구간 수의 word 하나다. thread group 하나가 묶음 하나를 편다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_INSTANCE_RUN_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render::instance_run_layout {
#define ROCKS_INSTANCE_RUN_CONSTANT inline constexpr rocks::uint32
#endif

// 묶음 하나의 인스턴스 수다. 마지막 묶음만 덜 찰 수 있다.
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunBatchSize = 64u;
// 구간의 첫 word와 묶음의 word에서 수(1–64)가 차지하는 아래 bit다. 위는 첫 행과 첫 구간이다.
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunCountBits = 7u;
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunCountMask = 127u;
// 구간의 둘째 word에서, 같은 묶음의 앞선 구간들이 가진 인스턴스 수(0–63)가 차지하는 아래 bit다.
// 위는 payload다.
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunPrefixBits = 6u;
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunPrefixMask = 63u;
ROCKS_INSTANCE_RUN_CONSTANT InstanceRunWords = 3u;

ROCKS_SHADER_STATIC_ASSERT(InstanceRunBatchSize == InstanceRunPrefixMask + 1u,
                           "a prefix must reach every instance of a batch");
ROCKS_SHADER_STATIC_ASSERT(InstanceRunBatchSize <= InstanceRunCountMask,
                           "a count must hold a full batch");

#undef ROCKS_INSTANCE_RUN_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::instance_run_layout
#endif
