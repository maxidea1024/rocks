#pragma once

#include "PlantGraft.h"
#include "PlantGraftStock.h"

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

// 붙는 점을 정한(AttachPlantGrafts) 나무에 작은 나무들을 옮겨 적는다(Docs/Design/Foliage 17.18절 —
// UE FPVGraft). 끝의 가지를 잇고, 굵기와 성장 자료를 맞추고, 번호와 키를 준다.
//
// stock: 붙일 나무들이다. host와 똑같이 성장 자료가 있거나 없다.
// tree: 새 점을 넣기 전 host의 관계다. 가지의 차례와 부모만 읽는다.
// baseRadii: 가지마다 시작하는 굵기(cm)다.
// radiusMatch: 작은 나무의 굵기를 붙는 점에 맞추는 비율이다.
//
// 오류: 점이나 가지의 수가 한도를 넘으면 CapacityExceeded, 취소, 할당 실패. 실패하면 host는 버려야
// 한다.
Result<void> JoinPlantGrafts(const PlantGraftStock& stock, Span<const PlantGraft> grafts,
                             const PlantSkeletonTree& tree, Span<const float> baseRadii,
                             float radiusMatch, PlantSkeleton& host,
                             const CancelToken& cancel) noexcept;

} // namespace rocks::plant
