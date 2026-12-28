#pragma once

#include "BakeSurfaceEvaluation.h"
#include "BakeSurfaceFailure.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

// 표면 평가다(Docs/Design/Ignis 14.9.5절 "묶음 조립"·14.9.9절 "평가 작업"). 묶음(표본점 64개)을
// 작업으로 나눠 돌리고 결과를 표면 채널의 자기 자리에 쓴다.
//
// 사용 예(격자 한 장):
//   PrepareBakeSurfaceChannels(pass.channels, side, side * side, channels);
//   const uint32 batches = BakeSurfaceBatchCount(evaluation);
//   for (uint32 first = 0; first < batches; first += BakeSurfaceTaskBatches) {
//       const uint32 count = Min(BakeSurfaceTaskBatches, batches - first);
//       auto failure = EvaluateBakeSurfaceBatches(allocator, evaluation, first, count);
//   }
namespace rocks::bake_surface {

// 작업 하나가 맡는 묶음 수다.
inline constexpr uint32 BakeSurfaceTaskBatches = 64;

// use의 채널을 size와 원소 수(격자는 size², 정점은 size)로 잡고 0으로 채운다. 다른 채널은 그대로다.
// 오류: 할당 실패.
ROCKS_IGNIS_API Result<void> PrepareBakeSurfaceChannels(const BakeSurfaceChannelUse& use,
                                                        uint32 size, usize elements,
                                                        BakeSurfaceChannels& channels) noexcept;

// 평가하지 않는 표면(plan.constant)의 값이다: transmission 1, emissive 0. 오류: 할당 실패.
ROCKS_IGNIS_API Result<void> FillConstantBakeSurface(const BakeSurfacePlan& plan,
                                                     BakeSurfaceChannels& channels) noexcept;

// evaluation의 묶음 수다(격자는 (quad, 삼각형) 16개, 정점은 64개가 한 묶음).
ROCKS_IGNIS_API uint32 BakeSurfaceBatchCount(const BakeSurfaceEvaluation& evaluation) noexcept;

// [firstBatch, firstBatch + batchCount) 묶음을 평가해 결과를 쓴다. 계산은 모두 결정적 부동소수
// 환경에서 한다. 평가가 실패하면 그 묶음에서 멈추고 실패를 값으로 돌려준다(오류가 아니다 — 부르는
// 쪽이 가장 앞 실패를 고른다). 오류: 할당 실패.
ROCKS_IGNIS_API Result<Optional<BakeSurfaceFailure>>
EvaluateBakeSurfaceBatches(Allocator& allocator, const BakeSurfaceEvaluation& evaluation,
                           uint32 firstBatch, uint32 batchCount) noexcept;

} // namespace rocks::bake_surface
