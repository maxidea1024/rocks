#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBoneWeights.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <Task/WorkerScheduler.h>

// 줄기와 잎이 따를 본이다(Docs/Design/Foliage 18.3, 18.4절).
namespace rocks::plant {

// body.mesh의 정점마다 따를 본과 가중치를 weights에 쓴다. 고리 하나의 정점은 모두 같다. 같은
// 입력이면 스레드의 수와 상관없이 같은 결과다.
//
// bones: BuildPlantBones가 body로 만든 것이다.
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: cancel이 취소되면 Cancelled. 할당 실패. 실패하면 weights의 내용은 정해지지 않는다.
//
// 스레드: 아무 스레드에서나 부른다. weights의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
WeighPlantTrunk(const PlantBody& body, const PlantBones& bones, WorkerScheduler* scheduler,
                Array<PlantBoneWeights>& weights, const CancelToken& cancel = {}) noexcept;

// 잎이 따를 본이다. bones는 그 잎이 붙은 나무의 것이다.
ROCKS_PLANTGRAPHTOOLS_API uint32 BoneOfPlantLeaf(const PlantBones& bones,
                                                 const PlantLeaf& leaf) noexcept;

} // namespace rocks::plant
