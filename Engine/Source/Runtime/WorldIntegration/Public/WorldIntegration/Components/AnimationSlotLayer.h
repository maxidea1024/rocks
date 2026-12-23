#pragma once

#include <Animation/BranchFilter.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 그래프가 없는 SkeletalMeshComponent가 슬롯 하나를 pose에 덮는 층이다
// (Docs/Design/AnimationComposition 7.2절). 앞 층의 결과 위에 이 슬롯을 쓰는 컴포지션 재생을
// 블렌드한다.
//
// 사용 예(상체만 덮는 층):
//   AnimationSlotLayer upper(allocator);
//   upper.slot = upperBody;                       // "UpperBody"
//   BranchFilter spine;
//   spine.boneName = spineName;                   // "spine_01"
//   (void)upper.branches.TryPushBack(spine);
//
// 수명: 할당기는 이 값보다 오래 살아야 한다.
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API AnimationSlotLayer {
    ROCKS_GENERATED_BODY()

    explicit AnimationSlotLayer(Allocator& allocator) noexcept : branches(allocator) {
    }

    // other를 깊게 복사한다(실패하면 그대로). 오류: 할당 실패.
    Result<void> TryCopyFrom(const AnimationSlotLayer& other) noexcept;

    // 스켈레톤에 있는 슬롯의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Slot Layer", Help = "Animation slot applied by this layer.")
    Name slot;
    // 덮을 본이다. 비어 있으면 온몸이다.
    ROCKS_PROPERTY(Edit, Category = "Slot Layer",
                   Help = "Bone branches this layer affects. Leave it empty for the whole body.")
    Array<BranchFilter> branches;
};

} // namespace rocks
