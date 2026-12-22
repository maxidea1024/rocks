#pragma once

#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeShadowUnitData.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>

namespace rocks::ignis {

// 정적 그림자 단위 하나를 굽는다(Docs/Design/Ignis 14.11.7–14.11.9절). 채널을 가진 광원마다 거리장
// (기본)이나 면적 그림자(useAreaShadowsForStationaryLight)를 만든다. 백엔드는 가림과 묻힘만
// 답하므로 결과는 스레드 수와 관계없이 같다.
//
// 인자:
// - unit: ListBakeWorkUnits가 만든 StaticShadow 단위다.
// - tiles: 그 할당의 BakeTileTriangles다.
// - backend: scene으로 Prepare를 마친 백엔드다.
// - splitter: 조각을 나누고 진행량을 받는다. 더한 진행량의 합은 MeasureBakeShadowWork와 같다.
//
// 예:
//   auto tiles = BakeTileTriangles::TryMake(scene, unit.allocation, allocator);
//   auto data = BakeStaticShadow(scene, unit, tiles.Value(), backend, splitter, cancel, allocator);
//
// 실패: InvalidArgument(단위 종류나 tiles가 다름, 해상도가 BakeMaxShadowResolution을 넘음),
// OutOfMemory, Cancelled, 백엔드의 오류.
ROCKS_IGNISCORE_API Result<BakeShadowUnitData>
BakeStaticShadow(const BakeScene& scene, const BakeWorkUnit& unit, const BakeTileTriangles& tiles,
                 BakeBackend& backend, BakeWorkSplitter& splitter, const CancelToken& cancel,
                 Allocator& allocator) noexcept;

// 단위 하나의 일의 양이다. 광선 수는 미리 알 수 없어 텍셀과 광원으로 어림한다(14.11.4절).
ROCKS_IGNISCORE_API uint64 MeasureBakeShadowWork(const BakeScene& scene,
                                                 const BakeWorkUnit& unit) noexcept;

} // namespace rocks::ignis
