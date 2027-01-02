#pragma once

#include <IgnisCore/Scene/BakeScene.h>

#include "BakeBox.h"

namespace rocks::ignis {

// 정적 그림자 깊이 맵이 덮는 중요 범위다(Docs/Design/Ignis 14.11.10절 — UE GPU Lightmass
// FScene::GatherImportanceVolumes). 장면 원점 기준이다.
//
// 중요도 볼륨의 상자를 합친 것이다. 없거나 크기가 0이면 그림자를 만드는 인스턴스의 상자를 합쳐
// 넓히고, 너무 크면 가운데만 남긴다. 그림자를 만드는 인스턴스도 없으면 원점 하나다.
//
// 결정적 부동소수점 상태에서 쓴다. 쓰는 메시의 모든 정점을 읽을 수 있다. 실패하면(OutOfMemory)
// out을 바꾸지 않는다.
ErrorCode MeasureBakeImportanceBox(const BakeScene& scene, Allocator& allocator,
                                   BakeBox& out) noexcept;

// 형상을 감싼 축에 나란한 상자다.
BakeBox BakeShapeBox(const VolumeShape& shape) noexcept;

} // namespace rocks::ignis
