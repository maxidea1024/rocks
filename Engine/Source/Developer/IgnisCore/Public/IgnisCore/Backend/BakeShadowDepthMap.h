#pragma once

#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeDepthMapUnitData.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>

namespace rocks::ignis {

// 정적 그림자 깊이 맵 단위 하나를 굽는다(Docs/Design/Ignis 14.11.10절). 볼륨·반투명·이동 객체처럼
// 라이트맵이 없는 것이 Stationary 광원의 정적 그림자를 받는 데 쓴다. 칸마다 광원에서 표면 쪽으로
// 광선 하나를 쏘고, 막는 가장 가까운 표면의 깊이를 남긴다.
//
// 인자:
// - unit: ListBakeWorkUnits가 만든 ShadowDepthMap 단위다.
// - backend: scene으로 Prepare를 마친 백엔드다.
// - splitter: 줄마다 나눈다. 더한 진행량의 합은 칸의 수다.
//
// 예:
//   auto data = BakeShadowDepthMap(scene, unit, backend, splitter, cancel, allocator);
//
// 실패: InvalidArgument(단위의 종류·광원·크기가 다름), OutOfMemory, Cancelled, 백엔드의 오류.
ROCKS_IGNISCORE_API Result<BakeDepthMapUnitData>
BakeShadowDepthMap(const BakeScene& scene, const BakeWorkUnit& unit, BakeBackend& backend,
                   BakeWorkSplitter& splitter, const CancelToken& cancel,
                   Allocator& allocator) noexcept;

} // namespace rocks::ignis
